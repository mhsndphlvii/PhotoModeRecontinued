// Photo Mode Extended, native edition: extends the game's own Photo Mode camera. No menu
// or camera of its own. Built for game build 1.0.2.1 only.
//  - The camera moves through walls and objects.
//  - Share (V) switches between the stock orbit camera and a free camera. No other button does.
//  - In free camera the D-pad, L1/R1 and the stick clicks work the camera, and the
//    game's menu does not get them.
//  - The keyboard flies too (Keys). It is read directly, whatever the runner makes of the keys.
//  - In free camera R2 rises and L2 sinks.
//  - A panel at the top right shows the controls all the time. L3+R3 (Alt+H) hides it.
//  - Options+R1 opens an extra tab, drawn over the game (panel): light presets, look and fly
//    speed. While it is open the stock menu gets no buttons. Circle, Options or Options+R1 closes it.
//  - Options with D-pad up or down zooms in or out (field of view), left or right tilts (roll).
//  - The extra tab can also save a photo with 1, 2 or 4 times the screen's resolution (takePhoto).
// Nothing here may unfreeze the world in Photo Mode: 0.8.0 to 0.8.2 did, and it hangs the game
// or corrupts its job queues (watchdog abort 0x2215C35, bad write 0x221C27E).
//
// Collision reaches the stock orbit photo camera in two places:
//  1. The shared third-person rig shortens the boom (collisionUpdate) and sets a flag. The
//     photo camera reads that flag and pulls itself in.
//  2. Otherwise the photo camera sweeps a sphere from its last position to the new one
//     (photoSweep) and scales the movement back when the sweep hits.
//
// Photo Mode has two cameras: the orbit camera, and one that only rotates in place, used when
// the player is in first person. The free camera is either of them with its final position
// replaced (orbitUpdate, standingUpdate). Look,
// roll and field of view stay native. The orbit pan and distance are held meanwhile
// (framingRead), so the left stick does not move the orbit camera behind the scenes.
//
// Input comes from the game's own pad object (padUpdate), so it works with every controller
// the game itself responds to. On Windows its entry in the pad's function table is replaced, not
// the function: the native version of Tequila puts its own function there, and gives up on all
// input when it finds the first bytes changed (PadSlot).
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include "window_shot.h"
#include "progress.h"
#include "sting.h"
#include <mmsystem.h>
#pragma comment(lib,"winmm.lib")
#include "logo.h"
#define GAME_CALL                        // how the game calls functions: here, like everyone else
#else
#include "linux/platform.h"              // PengVIn: the same game code inside a Linux program
#endif
#include <vise.h>
#include "version.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <deque>
#include <emmintrin.h>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

namespace {
const vise_host_api_v1* host;
vise_handle_t collisionHook{},sweepHook{},updateHook{},standingHook{},framingHook{},padHook{},lightHook{},addHook{},writeHook{},tickHook{},hudHook{};
std::atomic<bool> seen{};
uint8_t* game;

vise_str_view_t view(const char* s) { return {s,strlen(s)}; }

// The rig is shared with gameplay cameras. The collision object is always embedded in its
// camera at this offset; the camera's virtual type check (slot 1) tells which one it is.
constexpr size_t collisionInCamera=0x5C10, collidedFlag=0x116C;
constexpr uint32_t photoOrbitCamera=0x12FB39D9;
bool ownedByPhotoCamera(uint8_t* collision) {
    void* camera=collision-collisionInCamera;
    using IsA=bool(GAME_CALL*)(void*,uint32_t);
    return reinterpret_cast<IsA>((*static_cast<void***>(camera))[1])(camera,photoOrbitCamera);
}

using CollisionUpdate=void(GAME_CALL*)(uint8_t* collision,const void* params,float* position);
CollisionUpdate collisionOriginal;
void GAME_CALL collisionUpdate(uint8_t* collision,const void* params,float* position) {
    if(!ownedByPhotoCamera(collision)) return collisionOriginal(collision,params,position);
    const __m128 wanted=_mm_loadu_ps(position);
    collisionOriginal(collision,params,position);
    _mm_storeu_ps(position,wanted);
    collision[collidedFlag]&=~1;
    seen.store(true,std::memory_order_relaxed);
}

// Only the stock photo camera calls this. False means the path is clear.
bool GAME_CALL photoSweep(const void*,const void*,const void*,float,float* hitFraction) {
    *hitFraction=1.f;
    return false;
}

// Camera and director fields.
constexpr size_t right=0x20, front=0x30, upward=0x40, committed=0x50, usedFraming=0x6F08, lastOrbit=0x6F50;
constexpr size_t directorCamera=0x2D0, framingNow=0x390, framingTarget=0x3B0;

struct Vec {float x,y,z;};
Vec operator*(Vec a,float s) {return {a.x*s,a.y*s,a.z*s};}
Vec operator+(Vec a,Vec b) {return {a.x+b.x,a.y+b.y,a.z+b.z};}
template<class T> T get(const uint8_t* at) {T v;memcpy(&v,at,sizeof v);return v;}

// Positions are stored relative to a 32 m tile.
Vec readPosition(const uint8_t* at) {
    const auto v=get<Vec>(at);
    return {v.x+get<int16_t>(at+12)*32.f,v.y+get<int16_t>(at+14)*32.f,v.z};
}
void writePosition(uint8_t* at,Vec v) {
    const float limit=32.f*32000;
    const float tx=std::round(std::clamp(v.x,-limit,limit)/32),ty=std::round(std::clamp(v.y,-limit,limit)/32);
    v.x-=tx*32;v.y-=ty*32;
    const int16_t tile[]={int16_t(tx),int16_t(ty)};
    memcpy(at,&v,12);memcpy(at+12,tile,4);
}

std::atomic<uint8_t*> freeCamera{};     // the stock camera being flown, or null
std::atomic<uint8_t*> heldCamera{};     // the same, when it is an orbit camera with framing to hold
std::atomic<float> heldPan[2],heldDistance;

// Lines are written from game threads and logged by work().
std::mutex noteLock;
std::deque<std::string> notes;
template<class... A> void note(const char* format,A... args) {
    char text[320];
    snprintf(text,sizeof text,format,args...);
    std::lock_guard guard(noteLock);
    if(notes.size()<128) notes.emplace_back(text);
}
// For the start, on VISE's own thread: when that fails, work() never runs.
template<class... A> void noteNow(const char* format,A... args) {
    char text[320];
    snprintf(text,sizeof text,format,args...);
    host->log(host->ctx,VISE_LOG_INFO,view(text));
}

uint8_t* activeCamera() {
    auto director=get<uint8_t*>(game+0x98C14C8);
    return director?get<uint8_t*>(director+directorCamera):nullptr;
}
const char* cameraName(const uint8_t* camera) {
    if(!camera) return "none";
    const auto type=get<uint64_t>(camera)-reinterpret_cast<uint64_t>(game);
    return type==0x63D96D0?"orbit":type==0x63D95C0?"first person":"other";
}

// The constructor sets the last orbit position to the game's "no position" value.
bool fresh(const uint8_t* camera) {return !memcmp(camera+lastOrbit,game+0x98C13B0,16);}

using FramingRead=bool(GAME_CALL*)(uint8_t* director,float* out);
FramingRead framingOriginal;
// While a high-res photo is taken: the aperture and the last, unnamed number of the framing, both
// 0 to 1. Below 0: as the player has them.
struct Lens {float aperture=-1,last=-1;};
std::atomic<Lens> shotLens{};
std::atomic<Lens> playerLens{};
bool GAME_CALL framingRead(uint8_t* director,float* out) {
    const bool result=framingOriginal(director,out);
    playerLens=Lens{out[2],out[7]};
    const Lens lens=shotLens;
    if(lens.aperture>=0) out[2]=lens.aperture;
    if(lens.last>=0) out[7]=lens.last;
    auto camera=heldCamera.load(std::memory_order_acquire);
    if(camera && get<uint8_t*>(director+directorCamera)==camera && !fresh(camera)) {
        out[0]=heldPan[0];out[1]=heldPan[1];out[3]=heldDistance;
    }
    return result;
}
void restoreFraming(const uint8_t* camera) {
    auto director=get<uint8_t*>(game+0x98C14C8);
    if(!director || get<uint8_t*>(director+directorCamera)!=camera) return;
    // Both ends of a running blend, so a field of view change in progress still finishes.
    for(size_t set:{framingNow,framingTarget}) {
        auto f=reinterpret_cast<float*>(director+set);
        f[0]=heldPan[0];f[1]=heldPan[1];f[3]=heldDistance;
    }
}

// One of the eight numbers of the framing that the stock menu and our buttons both change. Ours go
// into the director and into the script's own copy, so both show the same. The degrees asked for
// are always on screen: what the game's range or a delay leaves out is added to the frame.
struct Shared {
    const char* name;int slot;size_t limits;float most;      // most: the widest believable range
    std::mutex lock{};
    bool mine=false,took=false;float value=0;                // the number we set, and whether the script has it
    float script=0;bool known=false;                         // the last other number the script gave
    bool pinned=false;float wanted=0;                        // degrees
    float slope=0,fromValue=0,fromSeen=0;int corrections=0;  // degrees for the whole range, measured
    ULONGLONG moved=0;

    static bool same(float a,float b) {return std::fabs(a-b)<=1e-4f;}
    static uint8_t* director() {return get<uint8_t*>(game+0x98C14C8);}
    float now(const uint8_t* d) const {return get<float>(d+(get<uint32_t>(d+0x424)?framingTarget:framingNow)+slot*4);}
    void set(uint8_t* d,float degrees) {
        value=std::clamp(fromValue+(degrees-fromSeen)/slope,0.f,1.f);
        for(size_t at:{framingNow,framingTarget}) memcpy(d+at+slot*4,&value,4);
        mine=true;
    }
    void reset() {std::lock_guard guard(lock);mine=pinned=known=took=false;}
    // After the stock update. "seen" is what it made of the setting, the result goes on screen.
    template<class Limit> float update(float seen,float move,Limit limit,const float* target=nullptr) {
        std::lock_guard guard(lock);
        if(target) {move=*target-(pinned?wanted:seen);if(std::fabs(move)<.01f) move=0;}
        const auto time=GetTickCount64();
        const auto d=director();
        if(move) {
            if(!pinned) {
                pinned=true;wanted=seen;corrections=0;
                if(d) {
                    fromValue=now(d);fromSeen=seen;
                    if(!slope) slope=get<float>(d+limits+4)-get<float>(d+limits);
                }
                if(!(std::fabs(slope)>1&&std::fabs(slope)<most&&fromValue>=0&&fromValue<=1)) slope=0;
            }
            wanted=limit(wanted,wanted+move);
            moved=time;
            if(d&&slope) set(d,wanted);
        } else if(pinned && time-moved>250) {
            if(std::fabs(wanted-seen)<.05f) {
                pinned=false;
                note("PhotoModeExtended: %s %.1f is the game's own setting now (%.3f)",name,wanted,value);
            } else if(d && slope && mine && corrections<4) {
                // Once it has settled: which way and how far the setting really goes.
                corrections++;moved=time;
                if(std::fabs(value-fromValue)>.02f) {
                    const float real=(seen-fromSeen)/(value-fromValue);
                    if(std::fabs(real)>1&&std::fabs(real)<most) {slope=real;fromValue=value;fromSeen=seen;set(d,wanted);}
                } else if(std::fabs(seen-fromSeen)<.5f) {fromValue=value;fromSeen=seen;set(d,wanted);}
                if(corrections==4) note("PhotoModeExtended: %s %.1f, the game's own setting gives %.1f (%.3f)",name,wanted,seen,value);
            }
        }
        return pinned?wanted:seen;
    }
    // The script hands over all eight numbers when one changes. An old number of ours is replaced,
    // a new one is the player using the stock menu, which then counts.
    void fromScript(float* all) {
        std::lock_guard guard(lock);
        float& v=all[slot];
        if(!mine) {script=v;known=true;return;}
        if(same(v,value)) {
            if(!took) note("PhotoModeExtended: the menu has our %s (%.3f)",name,value);
            took=true;
        } else if(GetTickCount64()-moved<500 || (!took && (!known || same(v,script)))) {
            if(!same(v,script)||!known) note("PhotoModeExtended: the menu had %s %.3f, given %.3f",name,v,value);
            script=v;known=true;took=false;
            v=value;
        } else {
            note("PhotoModeExtended: %s changed in the menu, %.3f to %.3f",name,value,v);
            script=v;mine=pinned=took=false;
        }
    }
} zoomSetting{"field of view",4,0x3D8,180},rollSetting{"roll",5,0x3E0,400};

// _SET_PHOTO_MODE_FILTER_SETTINGS. The first argument points at the script's own numbers.
struct ScriptCall {uint64_t* args;uint64_t* result;int32_t count;};
using FramingWrite=void(GAME_CALL*)(ScriptCall*);
FramingWrite writeOriginal;
void GAME_CALL framingWrite(ScriptCall* call) {
    if(const auto all=reinterpret_cast<float*>(call->args[0]);call->count>=0&&all) {
        zoomSetting.fromScript(all);rollSetting.fromScript(all);
    }
    writeOriginal(call);
}

bool photoOpen();
void work();

// The extra tab. Changed by the pad, read by the cameras and the overlay.
enum Row {rowLights,rowLook,rowFly,rowTime,rowWeather,rowWet,rowWorld,rowPhoto,rowCount};
// Only announced, never chosen. The ground's levels are all set and held (setWet, holdWet), but the game does not draw them in Photo Mode.
constexpr bool announced(int row) {return row==rowWet||row==rowWorld;}
constexpr int lookSteps[]={10,20,30,40,50,60,70,80,90,100,125,150,175,200};            // percent
constexpr float flySteps[]={.25f,.5f,1,2,3,4,6,8,12,16,24,40};                         // m/s
constexpr int presetSlots=5;
std::atomic<int> tabRow{},lookStep{9},flyStep{5},presetSlot{};
std::atomic<bool> tabOpen{},settingsChanged{};
enum LightJob {jobNone,jobSave,jobLoad};
std::atomic<int> lightJob{};
// High-resolution photo. The thread that takes it sets the stage; the pad and camera hooks and
// the overlay follow.
enum ShotStage {shotNone,shotCountdown,shotTiles,shotSaving};
std::atomic<int> shotStage{},shotScale{2};
std::atomic<bool> shotCancel{};
std::atomic<float> shotProgress{};                                  // 0 to 1
std::atomic<ULONGLONG> shotDone{};std::atomic<int> doneWide{},doneHigh{};
std::atomic<ULONGLONG> shotStart{};
void startPhoto();
std::atomic<int> rollMove{};                     // the same for roll, 1 is to the right
std::atomic<float> rollShown{};
std::atomic<ULONGLONG> rollTime{};
std::atomic<int> fovMove{};                      // -1, 0 or 1 while the buttons are held
std::atomic<float> fovShown{};
std::atomic<ULONGLONG> fovTime{};

// Time and weather, for as long as Photo Mode is open. Wanted by the pad, done by skyWork().
constexpr uint32_t joaat(const char* t) {
    uint32_t h=0;
    for(;*t;t++) {h+=uint8_t(*t>='A'&&*t<='Z'?*t+32:*t);h+=h<<10;h^=h>>6;}
    h+=h<<3;h^=h>>11;return h+(h<<15);
}
struct Weather {const char* words;uint32_t names[2];float rain=0;};   // the first one this game has is used; rain: at least this much
constexpr Weather weathers[]={{"As in the game",{}},{"Sunny",{joaat("SUNNY"),joaat("EXTRASUNNY")}},{"Clear",{joaat("CLEAR")}},{"Cloudy",{joaat("CLOUDS")}},
    {"Overcast",{joaat("OVERCAST")}},{"Dark clouds",{joaat("OVERCASTDARK")}},{"Misty",{joaat("MISTY")}},{"Fog",{joaat("FOG"),joaat("FOGGY")}},
    {"Drizzle",{joaat("DRIZZLE")},.3f},{"Rain",{joaat("RAIN")},.7f},{"Thunderstorm",{joaat("THUNDER")},1},{"Hail",{joaat("HAIL")},.7f},{"Hurricane",{joaat("HURRICANE")},1}};
static_assert(joaat("THUNDER")==0xB677829F);
constexpr int weatherCount=int(std::size(weathers)),timeSteps=48;     // half hours
std::atomic<uint32_t> weatherHash[weatherCount]{};                    // 0: not in this game
std::atomic<int> timeWant{-1},timeIs{-1},weatherWant{},weatherIs{},ownMinutes{-1};   // -1 and 0: the game's own
std::atomic<int> wetWant{-1},wetIs{-1};                             // tenths, -1: the game's own
std::atomic<bool> wetKnown{};
std::atomic<ULONGLONG> skyAsked{};

void changeRow(int by) {
    auto step=[&](std::atomic<int>& v,int count){v=std::clamp(v+by,0,count-1);};
    switch(tabRow) {
        case rowLights:presetSlot=(presetSlot+by+presetSlots)%presetSlots;break;
        case rowLook:step(lookStep,int(std::size(lookSteps)));settingsChanged=true;break;
        case rowFly:step(flyStep,int(std::size(flySteps)));settingsChanged=true;break;
        case rowPhoto:shotScale=by>0?shotScale==4?1:shotScale*2:shotScale==1?4:shotScale/2;break;
        case rowTime: {
            const int own=ownMinutes,now=timeWant;
            if(own<0) break;
            timeWant=((now>=0?now+by:by>0?own/30+1:(own+29)/30-1)+timeSteps)%timeSteps;skyAsked=GetTickCount64();
            break;
        }
        case rowWeather: {
            int next=weatherWant;
            do next=(next+by+weatherCount)%weatherCount; while(next && !weatherHash[next]);
            weatherWant=next;skyAsked=GetTickCount64();
            break;
        }
        case rowWet:if(wetKnown) {wetWant=(wetWant+1+by+12)%12-1;skyAsked=GetTickCount64();}break;
    }
}

// The game merges all controllers into this object once per input frame. It decodes the
// device into padRaw and padSticks, then derives what the rest of the game reads:
// padHeld, padAnalog (one float per button) and the two sticks at padLook.
constexpr size_t padIndex=0x2C, padHeld=0x30, padLook=0x40, padAnalog=0x48, padConnected=0x45C, padSticks=0x498, padRaw=0x4A8;
constexpr uint32_t l1=1u<<2,r1=1u<<3,triangle=1u<<4,circle=1u<<5,cross=1u<<6,square=1u<<7,share=1u<<8,options=1u<<11,
    up=1u<<12,right_=1u<<13,down=1u<<14,left=1u<<15,dpad=up|right_|down|left,face=0xF0;
std::atomic<ULONGLONG> photoTime{};      // last update of any Photo Mode camera
std::atomic<unsigned> toggles{};         // camera switches asked for so far
std::atomic<uint64_t> leftStick[4]{};    // x and y (up positive) as two floats
std::atomic<uint64_t> triggerPair[4]{};  // L2 and R2, 0 to 1, as two floats
std::atomic<bool> padSeen{};

constexpr uint32_t l3=1u<<9,r3=1u<<10;
std::atomic<bool> panelHidden{};         // L3+R3 or Alt+H
std::atomic<ULONGLONG> panelTime{};      // when it was last hidden or shown
std::atomic<bool> fast{},fastKey{};      // L3 switches it, Shift holds it
std::atomic<bool> resetZoom{},resetRoll{};
// What the player touched last. The guide draws its buttons.
enum Device {devXbox,devSony,devKeys};
std::atomic<int> device{devXbox};
std::atomic<ULONGLONG> speedTime{};
std::atomic<bool> placeWanted{};         // Options was pressed: Photo Mode may be next
std::atomic<float> keyX{},keyY{},keyLift{},keyLookX{},keyLookY{};
constexpr float fastTimes=3,keyLook=.6f;
enum Key:uint32_t {kW=1,kA=2,kS=4,kD=8,kUp=16,kDown=32,kLeft=64,kRight=128,kSpace=256,kCtrl=512,kShift=1024,kQ=2048,kE=4096,
    kZ=8192,kC=16384,kX=32768,kT=65536,kV=1u<<17,kEnter=1u<<18,kBack=1u<<19,kOne=1u<<20,kTwo=1u<<21,kAlt=1u<<22,kH=1u<<23,kF=1u<<24};
constexpr uint32_t kArrows=kUp|kDown|kLeft|kRight,kBody=kSpace|kCtrl|kShift,kView=kQ|kE|kZ|kC|kX|kOne|kTwo;
uint32_t readKeys() {
#ifdef _WIN32
    DWORD owner=0;
    GetWindowThreadProcessId(GetForegroundWindow(),&owner);
    if(owner!=GetCurrentProcessId()) return 0;
    constexpr int codes[]={'W','A','S','D',VK_UP,VK_DOWN,VK_LEFT,VK_RIGHT,VK_SPACE,VK_CONTROL,VK_SHIFT,'Q','E','Z','C','X','T','V',VK_RETURN,VK_BACK,'1','2',VK_MENU,'H','F'};
    uint32_t down=0;
    for(size_t i=0;i<std::size(codes);i++) if(GetAsyncKeyState(codes[i])&0x8000) down|=1u<<i;
    return down;
#else
    return 0;
#endif
}

// The pad object holds all controllers in one, and a runner may add the keyboard to it. So a key or
// mouse button that is down means the keyboard; a pad that moves without one is a real controller.
// Which make: Windows' own Xbox interface sees it move, or else a Sony controller is plugged in.
#ifdef _WIN32
bool anyKeyDown() {
    DWORD owner=0;
    GetWindowThreadProcessId(GetForegroundWindow(),&owner);
    if(owner!=GetCurrentProcessId()) return false;
    for(int k=1;k<255;k++) if((k<0xC3||k>0xDA) && GetAsyncKeyState(k)&0x8000) return true;      // 0xC3 to 0xDA are pad buttons
    return false;
}
struct XState {DWORD packet;WORD buttons;BYTE triggers[2];SHORT sticks[4];};
bool xboxMoves() {
    using GetState=DWORD(WINAPI*)(DWORD,XState*);
    static const auto state=[]()->GetState {
        const auto m=LoadLibraryExW(L"xinput1_4.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        return m?reinterpret_cast<GetState>(reinterpret_cast<void*>(GetProcAddress(m,"XInputGetState"))):nullptr;
    }();
    static DWORD packets[4]{};static bool known[4]{};
    bool moves=false;
    for(DWORD i=0;state && i<4;i++) {
        XState now{};
        if(state(i,&now)) {known[i]=false;continue;}
        if(known[i] && now.packet!=packets[i]) moves=true;
        if(now.buttons||now.triggers[0]>50||now.triggers[1]>50) moves=true;
        for(int v:now.sticks) if(std::abs(v)>10000) moves=true;
        packets[i]=now.packet;known[i]=true;
    }
    return moves;
}
bool sonyConnected() {
    UINT count=0;
    if(GetRawInputDeviceList(nullptr,&count,sizeof(RAWINPUTDEVICELIST))||!count) return false;
    std::vector<RAWINPUTDEVICELIST> list(count+8);count=UINT(list.size());
    const UINT got=GetRawInputDeviceList(list.data(),&count,sizeof(RAWINPUTDEVICELIST));
    if(got==UINT(-1)) return false;
    for(UINT i=0;i<got;i++) {
        if(list[i].dwType!=RIM_TYPEHID) continue;
        RID_DEVICE_INFO info{};info.cbSize=sizeof info;UINT size=sizeof info;
        const UINT read=GetRawInputDeviceInfoW(list[i].hDevice,RIDI_DEVICEINFO,&info,&size);
        if(read!=UINT(-1)&&read && info.hid.dwVendorId==0x054C && info.hid.usUsagePage==1 && (info.hid.usUsage==4||info.hid.usUsage==5)) return true;
    }
    return false;
}
std::atomic<int> padKind{devXbox};
std::atomic<bool> asking{};
// On a thread of its own: asking about controllers that are not there can take milliseconds.
void askPadKind() {
    if(asking.exchange(true)) return;
    try {
        std::thread([] {
            try {
                padKind=xboxMoves()||!sonyConnected()?devXbox:devSony;
                if(device!=devKeys) device=padKind.load();
            } catch(const std::exception&) {}
            asking=false;
        }).detach();
    } catch(const std::exception&) {asking=false;}
}
struct Touch {
    ULONGLONG looked=0,keyed=0,asked=0;bool moving=false,before=false;
    void key() {keyed=GetTickCount64();device=devKeys;moving=false;}
    void update(bool padMoves,bool pressed,bool open) {
        const auto now=GetTickCount64();
        // The moment a pad starts to move is always looked at: the key behind it may be up again soon.
        const bool starts=pressed||(padMoves&&!before);
        before=padMoves;
        if(!starts && now-looked<(open?25u:100u)) return;
        looked=now;
        if(anyKeyDown()) return key();
        if(keyed && now-keyed<300) return;                             // the runner's echo of a key dies away
        if(padMoves) {
            const bool first=!moving||device==devKeys;
            device=padKind.load();
            if(now-asked>(first&&open?150u:open?700u:5000u)) {asked=now;askPadKind();}
        }
        moving=padMoves;
    }
} touch;
#else
struct Touch {void key() {} void update(bool,bool,bool) {}} touch;
#endif

// Turns button changes into actions. Returns the buttons to hide from the game.
struct Buttons {
    std::mutex lock;
    uint32_t pads[4]{},held=0,hidden=0;
    bool combined=false;                 // Options was used with another button
    ULONGLONG lastSwitch=0,repeatAt=0;
    uint32_t stale=0;                    // held since before the buttons got another meaning: these do nothing until let go
    uint32_t repeating=0,clicks=0;       // the D-pad direction that repeats; stick clicks that began in free camera
    uint32_t rawHeld=0,echo=0,keys=0;    // echo: buttons the runner pressed because of a key of ours
    ULONGLONG keyTime=0;
    bool bothSticks=false;               // L3 and R3 were down together: neither acts alone
    bool moves[4]{};                     // a stick or trigger of this pad is off its rest

    void switchCamera(const char* name) {
        const auto now=GetTickCount64();
        if(now-lastSwitch>150) {
            ++toggles;
            if(auto camera=activeCamera()) note("PhotoModeExtended: %s pressed, Photo Mode camera: %s",name,cameraName(camera));
        }
        lastSwitch=now;
    }
    void steer(uint32_t pressed) {
        auto go=[](int by) {int row=tabRow;do row=(row+by+rowCount)%rowCount; while(announced(row));tabRow=row;};
        if(pressed&up) go(-1);
        if(pressed&down) go(1);
        if(pressed&left) changeRow(-1);
        if(pressed&right_) changeRow(1);
    }
    void showTab(bool show) {
        if(tabOpen.exchange(show)==show) return;
        stale=held;repeating=0;
        note("PhotoModeExtended: extra tab %s",show?"opened":"closed");
    }
    // Several pads can carry the same controller, so they count as one.
    uint32_t update(uint32_t index,uint32_t now,bool moved) {
        std::lock_guard guard(lock);
        pads[index]=now;moves[index]=moved;
        const uint32_t before=held,rawBefore=rawHeld;
        rawHeld=pads[0]|pads[1]|pads[2]|pads[3];
        const bool open=photoOpen(),taking=open && shotStage==shotTiles;
        touch.update(rawHeld||moves[0]||moves[1]||moves[2]||moves[3],rawHeld&~rawBefore,open);
        // A long hitch, such as the game loading a kind of weather, is not the end of Photo Mode.
        if(!open && GetTickCount64()-photoTime>1500) tabOpen=false;
        const bool wasOpen=open && tabOpen,flying=open && freeCamera.load();
        const bool steering=flying && !wasOpen; // the buttons work the camera
        const uint32_t keysBefore=keys;
        keys=open && !taking?readKeys():0;
        const uint32_t typed=keys&~keysBefore;
        if(typed) touch.key();
        // A runner that turns keys into buttons would press Circle, L1 and so on along with our keys.
        const auto clock=GetTickCount64();
        const uint32_t ours=kT|(wasOpen||steering?kBody|kView|kArrows:0)|(wasOpen?kEnter|kBack|kF:0)|((keys&(kAlt|kH))==(kAlt|kH)?uint32_t(kH):0);
        if(keys&ours) keyTime=clock;
        const uint32_t newRaw=rawHeld&~rawBefore;
        if(keyTime && clock-keyTime<150) echo|=newRaw&~(share|options);
        echo&=rawHeld;
        uint32_t virtualHeld=keys&kV?share:0;
        if(wasOpen) virtualHeld|=(keys&kUp?up:0)|(keys&kDown?down:0)|(keys&kLeft?left:0)|(keys&kRight?right_:0)|
            (keys&kEnter?cross:0)|(keys&kX?square:0)|(keys&kF?triangle:0)|(keys&kBack?circle:0);
        held=(rawHeld&~echo)|virtualHeld;
        auto axis=[&](uint32_t plus,uint32_t minus){return float(bool(keys&plus))-float(bool(keys&minus));};
        keyX=flying?axis(kD,kA):0;keyY=flying?axis(kW,kS):0;
        keyLift=flying?axis(kSpace,kCtrl):0;
        fastKey=flying&&keys&kShift;
        keyLookX=steering?axis(kRight,kLeft)*keyLook:0;keyLookY=steering?axis(kDown,kUp)*keyLook:0;
        const uint32_t pressed=held&~before,released=before&~held;
        // The camera must not move while the tiles are taken: every button is ours, Circle stops.
        if(taking) {
            if(pressed&circle || newRaw&circle) shotCancel=true;
            hidden=rawHeld;
            fovMove=rollMove=0;combined=true;
            return hidden;
        }
        // Square is the stock menu's Restore Default and Delete Light, for a row nobody looks at in free camera.
        const uint32_t block=!open?0:wasOpen?l1|r1|l3|r3|face|dpad|share|options:steering?l1|r1|l3|r3|dpad|square:held&options?l1|r1|dpad:0;
        // L3 and R3 together, or Alt and H: the panel. The second of the two is hidden from the game.
        constexpr uint32_t sticks=l3|r3;
        const bool both=open && (held&sticks)==sticks;
        if((both&&!bothSticks) || (typed&(kAlt|kH) && (keys&(kAlt|kH))==(kAlt|kH))) {
            panelHidden=!panelHidden;panelTime=clock;
            note("PhotoModeExtended: controls %s",panelHidden?"hidden":"shown");
        }
        if(both) bothSticks=true;
        // A hidden press stays hidden until released, so closing the tab with Circle does
        // not also leave Photo Mode.
        hidden=(hidden|(pressed&(block|(both?sticks:0)))|(wasOpen||steering?held&block&~options:0))&held;
        stale&=held;
        const uint32_t live=held&~stale;

        if(pressed&share && !wasOpen) {switchCamera("Share");stale|=held&dpad;}
        if(pressed&options) {combined=false;placeWanted=true;}
        if(held&options && open && pressed&(l1|r1|dpad)) combined=true;
        if(released&options && !combined && wasOpen) showTab(false);
        if(typed&kT) {
            showTab(!wasOpen);
            fovMove=rollMove=0;
            return hidden|echo;
        }
        const bool chord=open && held&options,view=(chord&&!wasOpen)||steering;
        const int turn=(view?bool(live&right_)-bool(live&left):0)+(steering?bool(keys&kE)-bool(keys&kQ):0);
        const int widen=(view?bool(live&down)-bool(live&up):0)+(steering?bool(keys&kC)-bool(keys&kZ):0);
        rollMove=std::clamp(turn,-1,1);
        fovMove=std::clamp(widen,-1,1);                     // up zooms in
        if(steering) clicks|=pressed&sticks;
        if(steering && !chord) {
            if(released&clicks&l3 && !bothSticks) {fast=!fast;speedTime=clock;}      // on release: it may become L3+R3
            if((released&clicks&r3 && !bothSticks) || typed&kX) resetZoom=resetRoll=true;
            const int faster=bool(pressed&r1||typed&kTwo)-bool(pressed&l1||typed&kOne);
            if(faster) {flyStep=std::clamp<int>(flyStep+faster,0,int(std::size(flySteps))-1);settingsChanged=true;speedTime=clock;}
        }
        clicks&=held;
        if(!(held&sticks)) bothSticks=false;
        if(chord && pressed&r1) showTab(!wasOpen);
        else if(wasOpen && pressed&circle) showTab(false);
        else if(wasOpen) {
            // Up and down win over left and right, so that a thumb a little off does not change a value.
            const uint32_t rows=live&(up|down),now=pressed&(rows?up|down:dpad);
            repeating&=live;
            if(now) {steer(now);repeating=now;repeatAt=clock+400;}
            else if(repeating && clock>=repeatAt && (rows||tabRow!=rowLights)) {steer(repeating);repeatAt=clock+(rows?160:110);}
            if(tabRow==rowLights && pressed&triangle) lightJob=jobLoad;       // Cross only takes the photo
            if(tabRow==rowLights && pressed&square) lightJob=jobSave;
            if(tabRow==rowPhoto && pressed&cross && shotStage==shotNone) {showTab(false);startPhoto();}
        }
        return hidden|echo;
    }
} buttons;

using PadUpdate=void(GAME_CALL*)(uint8_t* pad);
PadUpdate padOriginal;
constexpr uint64_t padFunction=0x07A4150;
constexpr uint8_t padBytes[]={0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x81,0xEC,0xF8,0x00,0x00,0x00,0xC5,0x78,0x29,0x8C,0x24};
void GAME_CALL padUpdate(uint8_t* pad) {
    padOriginal(pad);
    const auto index=get<uint32_t>(pad+padIndex);
    if(index>=4) return;
    const bool connected=pad[padConnected]&1;
    float stick[2]{},trigger[2]{};
    if(connected) {
        stick[0]=get<float>(pad+padSticks);
        stick[1]=-get<float>(pad+padSticks+4);
        memcpy(trigger,pad+padAnalog,8);
        padSeen.store(true,std::memory_order_relaxed);
    }
    bool moved=trigger[0]>.2f||trigger[1]>.2f;
    if(connected) for(int i=0;i<4;i++) moved|=std::fabs(get<float>(pad+padSticks+i*4))>.35f;
    const uint32_t hide=buttons.update(index,connected?get<uint32_t>(pad+padRaw):0,moved);
    leftStick[index]=get<uint64_t>(reinterpret_cast<uint8_t*>(stick));
    triggerPair[index]=get<uint64_t>(reinterpret_cast<uint8_t*>(trigger));
    if(!connected) return;
    if(shotStage==shotTiles && photoOpen()) {                         // no sticks or triggers either
        memset(pad+padHeld,0,4);memset(pad+padLook,0,8);memset(pad+padAnalog,0,16*4);
        leftStick[index]=triggerPair[index]=0;
        return;
    }
    if(hide) {
        const uint32_t shown=get<uint32_t>(pad+padHeld)&~hide;
        memcpy(pad+padHeld,&shown,4);
        for(int i=2;i<16;i++) if(hide>>i&1) memset(pad+padAnalog+i*4,0,4);
    }
    if(const float x=keyLookX,y=keyLookY;x||y) {                         // up is negative, like the stick
        auto with=[&](size_t at,float key){const float v=get<float>(pad+at);return std::clamp((std::isfinite(v)?v:0)+key,-1.f,1.f);};
        const float now[]={with(padLook,x),with(padLook+4,y)};
        memcpy(pad+padLook,now,8);
    }
    const int look=lookSteps[lookStep];
    if(look!=100 && photoOpen()) for(int i=0;i<2;i++) {
        const float v=std::clamp(get<float>(pad+padLook+i*4)*float(look)/100,-1.f,1.f);
        memcpy(pad+padLook+i*4,&v,4);
    }
}
#ifdef _WIN32
// The game only ever calls padUpdate through this entry of the pad's function table. Whatever is
// at padFunction, the game's own code or a runner's, still runs first, no matter which of us
// came first. A runner may also have put its own function into the entry: then that one runs first.
struct PadSlot {
    static constexpr uint64_t rva=0x65F1CD0;
    bool on=false;
    void* before=nullptr;                                             // what we found there
    static bool code(const void* at) {
        MEMORY_BASIC_INFORMATION m{};
        return at && VirtualQuery(at,&m,sizeof m) && m.State==MEM_COMMIT &&
            m.Protect&(PAGE_EXECUTE|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY) && !(m.Protect&PAGE_GUARD);
    }
    static bool swap(void* from,void* to) {
        const auto slot=reinterpret_cast<void**>(game+rva);
        DWORD old=0,unused=0;
        if(!VirtualProtect(slot,sizeof *slot,PAGE_READWRITE,&old)) return false;
        const bool done=InterlockedCompareExchangePointer(slot,to,from)==from;
        VirtualProtect(slot,sizeof *slot,old,&unused);
        return done;
    }
    vise_status_t install() {
        before=get<void*>(game+rva);
        if(before!=game+padFunction) noteNow("PhotoModeExtended: the runner has its own controller function");
        if(!code(before)) return VISE_ERR_UNAVAILABLE;
        padOriginal=reinterpret_cast<PadUpdate>(before);               // before the first call can arrive
        if(!swap(before,reinterpret_cast<void*>(&padUpdate))) return VISE_ERR_UNAVAILABLE;
        on=true;
        return VISE_OK;
    }
    void remove() {
        if(!on) return;
        if(!swap(reinterpret_cast<void*>(&padUpdate),before))
            note("PhotoModeExtended: the pad entry was changed by something else and stays");
        on=false;
    }
} padSlot;
#endif
struct Stick {float x=0,y=0;};
Stick readStick() {
    Stick out;
    for(auto& raw:leftStick) {
        const auto bits=raw.load(std::memory_order_relaxed);
        const auto s=get<Stick>(reinterpret_cast<const uint8_t*>(&bits));
        const float length=std::sqrt(s.x*s.x+s.y*s.y);
        constexpr float deadZone=.16f;
        if(!(length>deadZone)) continue;
        const float amount=(std::min(length,1.f)-deadZone)/(1-deadZone);
        if(amount*amount>out.x*out.x+out.y*out.y) out={s.x/length*amount,s.y/length*amount};
    }
    // The runner may turn the same keys into the stick, so the larger one counts, not the sum.
    if(const float x=keyX,y=keyY,length=std::sqrt(x*x+y*y);length>0) out={x/length,y/length};
    return out;
}

// R2 minus L2, -1 to 1.
float readLift() {
    float sink=0,rise=0;
    for(auto& raw:triggerPair) {
        const auto bits=raw.load(std::memory_order_relaxed);
        const auto pair=get<Stick>(reinterpret_cast<const uint8_t*>(&bits));
        auto pull=[](float v){constexpr float deadZone=.08f;return v>deadZone?(std::min(v,1.f)-deadZone)/(1-deadZone):0.f;};
        sink=std::max(sink,pull(pair.x));
        rise=std::max(rise,pull(pair.y));
    }
    return std::clamp(rise-sink+keyLift.load(),-1.f,1.f);
}


// In the frame both cameras hand to the renderer: field of view in degrees.
constexpr size_t cameraFov=0x70;
constexpr float fovPerSecond=25,rollPerSecond=30;

// Replaces direction and field of view in that frame while the tiles of a photo are taken. The
// camera gets its own values back before it updates again.
constexpr size_t frameStart=0x20,frameSize=0x40;       // right, front, up, position
struct Stage {
    std::mutex lock;
    bool on=false,based=false,zoom=false;
    hires::Aim aim;float aspect=16.f/9;int scale=1;
    unsigned wanted=0,shown=0;                         // the hook reports which aim it has used
    uint8_t* camera=nullptr;
    alignas(16) uint8_t base[frameSize]{};float baseFov=0;
    alignas(16) uint8_t own[frameSize]{};float ownFov=0;bool replaced=false;

    void before(uint8_t* c) {
        std::lock_guard guard(lock);
        if(!replaced||c!=camera) return;
        memcpy(c+frameStart,own,frameSize);memcpy(c+cameraFov,&ownFov,4);
        replaced=false;
    }
    void after(uint8_t* c) {
        std::lock_guard guard(lock);
        if(!on) return;
        if(!based) {
            based=true;camera=c;
            memcpy(base,c+frameStart,frameSize);baseFov=get<float>(c+cameraFov);
        }
        if(c!=camera) return;
        memcpy(own,c+frameStart,frameSize);ownFov=get<float>(c+cameraFov);
        replaced=true;
        memcpy(c+frameStart,base,frameSize);
        float fov=baseFov;
        if(zoom) {
            const float tall=std::tan(baseFov*3.14159265f/360);
            const auto turned=hires::aimed(aim,tall*aspect,tall);
            const Vec r=get<Vec>(base),f=get<Vec>(base+0x10),u=get<Vec>(base+0x20);
            size_t at=frameStart;
            for(const auto& v:{turned.right,turned.front,turned.up}) {
                const Vec world=r*v.x+f*v.y+u*v.z;
                memcpy(c+at,&world,12);                          // the fourth number is not ours
                at+=0x10;
            }
            fov=hires::zoomed(baseFov,scale);
        }
        memcpy(c+cameraFov,&fov,4);
        shown=wanted;
    }
    // From the photo thread.
    void begin(float shape,int by) {std::lock_guard guard(lock);on=true;based=zoom=false;aspect=shape;scale=by;++wanted;}
    void look(hires::Aim a) {std::lock_guard guard(lock);aim=a;zoom=true;++wanted;}
    void end() {std::lock_guard guard(lock);on=false;shotLens=Lens{};}
    bool ready() {std::lock_guard guard(lock);return based && shown==wanted;}
    float fov() {std::lock_guard guard(lock);return baseFov;}
} stage;

// Called around the stock update of either camera.
struct Flight {
    Vec position{},start{};
    alignas(16) uint8_t stock[16]{};
    unsigned handled=0;
    LONGLONG last=0;                     // last update of any Photo Mode camera
    LONGLONG lastFree=0;
    float elapsed=0,frame=0;
    float startFov=0;                    // when free camera went on, for R3
    float mostStick=0,mostLift=0;bool keyed=false;          // for the log: did any input arrive
    // A camera value we replace. One camera rewrites it every frame, the other keeps what it finds,
    // so it gets its own back before it updates.
    struct Lens {
        uint8_t* camera=nullptr;float stock=0,ours=0;
        void before(uint8_t* c,size_t at) {
            if(c==camera && get<float>(c+at)==ours) memcpy(c+at,&stock,4);
            camera=nullptr;
        }
        float read(uint8_t* c,size_t at) {return stock=get<float>(c+at);}
        void write(uint8_t* c,size_t at,float v) {camera=c;ours=v;memcpy(c+at,&v,4);}
    } fov;
    void lens(uint8_t* camera) {
        const float usual=fov.read(camera,cameraFov),moved=float(fovMove)*fovPerSecond*frame;
        const bool back=resetZoom.exchange(false)&&startFov>0;
        const float wanted=zoomSetting.update(usual,moved,[&](float,float to) {return std::clamp(to,std::min(usual,5.f),std::max(usual,130.f));},back?&startFov:nullptr);
        if(moved||back) {fovShown=wanted;fovTime=GetTickCount64();}
        fov.write(camera,cameraFov,wanted);
    }
    // Tilts the finished frame around its viewing direction. The camera gets its level axes back
    // before it updates again, so moving sideways stays level too.
    struct Roll {
        float seen=0;bool stopped=false;
        uint8_t* camera=nullptr;alignas(16) uint8_t level[0x30]{};
        void before(uint8_t* c) {
            if(c==camera) memcpy(c+right,level,sizeof level);
            camera=nullptr;
        }
        void after(uint8_t* c,float frame) {
            const int move=rollMove;
            if(!move) stopped=false;
            // The game's own roll, except when looking straight up or down, where there is none.
            const Vec own=get<Vec>(c+right),top0=get<Vec>(c+upward);
            if(std::fabs(get<Vec>(c+front).z)<.995f) seen=std::atan2(-own.z,top0.z)*57.29578f;
            const bool toLevel=resetRoll.exchange(false);const float zero=0;
            const float wanted=rollSetting.update(seen,stopped?0:float(move)*rollPerSecond*frame,[&](float from,float to) {
                if(from*float(move)<0 && to*float(move)>=0) {stopped=true;return 0.f;}       // level: stays until pressed again
                return to>180?to-360:to<-180?to+360:to;
            },toLevel?&zero:nullptr);
            if(move||toLevel) {rollShown=wanted;rollTime=GetTickCount64();}
            const float degrees=wanted-seen;
            if(std::fabs(degrees)<.01f) return;
            camera=c;memcpy(level,c+right,sizeof level);
            const float a=degrees*.01745329f,co=std::cos(a),si=std::sin(a);
            const Vec side=get<Vec>(c+right),top=get<Vec>(c+upward);
            const Vec newSide=side*co+top*-si,newTop=top*co+side*si;
            memcpy(c+right,&newSide,12);memcpy(c+upward,&newTop,12);
        }
    } roll;
    const LONGLONG frequency=[]{LARGE_INTEGER f;QueryPerformanceFrequency(&f);return f.QuadPart;}();
    float seconds(LONGLONG ticks) const {return float(double(ticks)/double(frequency));}

    void stop() {freeCamera=nullptr;heldCamera=nullptr;fast=false;}
    void ended(const char* how) {
        const Vec d=position+start*-1;
        note("PhotoModeExtended: free camera %s, ended %.1f m from where it started; most stick %.2f, lift %.2f, keys %s",
            how,std::sqrt(d.x*d.x+d.y*d.y+d.z*d.z),mostStick,mostLift,keyed?"used":"not used");
    }
    void before(uint8_t* camera,bool orbit) {
        LARGE_INTEGER time;QueryPerformanceCounter(&time);
        const float gap=seconds(time.QuadPart-last);
        last=time.QuadPart;
        photoTime=GetTickCount64();
        if(gap>.5f) {
            handled=toggles;                                  // presses made outside Photo Mode
        }
        if(orbit?gap>.1f && fresh(camera):gap>2) {
            // Photo Mode was just opened, not a hitch: normal lens, extra tab closed.
            tabOpen=false;lightJob=jobNone;zoomSetting.reset();rollSetting.reset();
        }
        frame=std::clamp(gap,0.f,.05f);
        auto flying=freeCamera.load();
        if(!flying) return;
        const float away=seconds(last-lastFree);
        if(flying!=camera) {
            if(away>.5f) {ended("left");stop();}              // the flown camera is gone
        } else if(orbit?away>.1f && fresh(camera):away>2) {
            ended("left");stop();                             // Photo Mode was opened again
        } else {
            elapsed=away;
            lastFree=last;
            if(!orbit) memcpy(camera+committed,stock,16);     // this camera reads its own position
        }
    }
    void after(uint8_t* camera,bool orbit) {
        const auto active=activeCamera();
        if(active && active!=camera) return;
        lens(camera);
        const unsigned count=toggles;
        const bool pressed=count!=handled;
        handled=count;
        if(pressed && freeCamera.load()==camera) {
            stop();
            if(orbit) restoreFraming(camera);
            ended("off");
            return;
        }
        if(pressed) {
            position=start=readPosition(camera+committed);
            elapsed=0;
            lastFree=last;
            startFov=get<float>(camera+cameraFov);
            fast=false;mostStick=mostLift=0;keyed=false;
            if(orbit) {
                const auto framing=reinterpret_cast<const float*>(camera+usedFraming);
                heldPan[0]=framing[0];heldPan[1]=framing[1];heldDistance=framing[3];
                heldCamera.store(camera,std::memory_order_release);
            }
            freeCamera=camera;
            note("PhotoModeExtended: free camera on (%s)",cameraName(camera));
        }
        if(freeCamera.load()!=camera) return;
        memcpy(stock,camera+committed,16);
        const auto in=readStick();
        const float lift=readLift(),step=flySteps[flyStep]*(fast||fastKey?fastTimes:1)*std::clamp(elapsed,0.f,.1f);
        mostStick=std::max(mostStick,std::sqrt(in.x*in.x+in.y*in.y));mostLift=std::max(mostLift,std::fabs(lift));
        if(keyX||keyY||keyLift) keyed=true;
        auto next=position+get<Vec>(camera+front)*(in.y*step)+get<Vec>(camera+right)*(in.x*step);
        next.z+=lift*step;
        if(std::isfinite(next.x+next.y+next.z)) position=next;
        writePosition(camera+committed,position);
    }
} flight;

// What only the renderer should see goes on last and comes off first.
void undress(uint8_t* camera) {stage.before(camera);flight.roll.before(camera);flight.fov.before(camera,cameraFov);}
void dress(uint8_t* camera) {
    if(activeCamera()!=camera) return;
    flight.roll.after(camera,flight.frame);
    stage.after(camera);
}
using OrbitUpdate=void(GAME_CALL*)(uint8_t* camera);
OrbitUpdate orbitOriginal;
void GAME_CALL orbitUpdate(uint8_t* camera) {
    undress(camera);
    flight.before(camera,true);
    orbitOriginal(camera);
    flight.after(camera,true);
    dress(camera);
    work();
}
using StandingUpdate=bool(GAME_CALL*)(uint8_t* camera);
StandingUpdate standingOriginal;
bool GAME_CALL standingUpdate(uint8_t* camera) {
    undress(camera);
    flight.before(camera,false);
    const bool ready=standingOriginal(camera);
    if(ready) {
        flight.after(camera,false);
        dress(camera);
    }
    work();
    return ready;
}

bool photoOpen() {
    const auto time=photoTime.load();
    return time && GetTickCount64()-time<400;
}

// The studio lights of Photo Mode: an array the game's own script sets through natives. Each
// setter writes a field and one of the two changed flags, which is what loading does.
constexpr size_t lightSize=0x90,lightPosition=0x10,lightVisible=0x40,lightEnd=0x7E,lightFree=0x7F,lightChanged=0x80;
constexpr int maxLights=16;
struct SavedLight {uint8_t near_,pad[3];uint8_t data[lightEnd-lightPosition];uint8_t pad2[2];};
struct Preset {int32_t count;Vec player;float heading;SavedLight lights[maxLights];};
struct Settings {
    char magic[8]={'P','M','X','0','0','0','1',0};
    int32_t look=9,fly=5;
    Preset presets[presetSlots]{};
} settings;
std::atomic<int> presetCounts[presetSlots]{};
std::mutex messageLock;
std::string message;ULONGLONG messageTime=0;
void say(const char* text) {
    {std::lock_guard guard(messageLock);message=text;messageTime=GetTickCount64();}
    note("PhotoModeExtended: %s",text);
}

#ifdef _WIN32
using Path=std::wstring;
bool openFile(FILE*& f,const Path& path,bool write) {return !_wfopen_s(&f,path.c_str(),write?L"wb":L"rb") && f;}
bool replaceFile(const Path& from,const Path& to) {return MoveFileExW(from.c_str(),to.c_str(),MOVEFILE_REPLACE_EXISTING);}
Path settingsPath() {
    HMODULE self{};wchar_t path[1024]{};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(&settings),&self);
    const auto n=GetModuleFileNameW(self,path,1024);
    if(!n||n>=1024) return {};
    std::wstring out(path);
    const auto dot=out.rfind(L'.');
    return out.substr(0,dot)+L".dat";
}
#else
using Path=std::string;
bool openFile(FILE*& f,const Path& path,bool write) {f=path.empty()?nullptr:fopen(path.c_str(),write?"wbe":"rbe");return f!=nullptr;}
bool replaceFile(const Path& from,const Path& to) {return !rename(from.c_str(),to.c_str());}
Path settingsPath() {return platform::settingsFile();}
#endif
int lightsOn(const Preset& p);
void showSettings() {
    lookStep=std::clamp<int>(settings.look,0,int(std::size(lookSteps))-1);
    flyStep=std::clamp<int>(settings.fly,0,int(std::size(flySteps))-1);
    for(int i=0;i<presetSlots;i++) {
        auto& count=settings.presets[i].count;
        if(count<0||count>maxLights) count=0;
        presetCounts[i]=lightsOn(settings.presets[i]);
    }
}
void loadSettings() {
    settings={};
    if(FILE* f=nullptr;openFile(f,settingsPath(),false)) {
        Settings read;
        if(fread(&read,sizeof read,1,f)==1 && !memcmp(read.magic,settings.magic,8)) settings=read;
        fclose(f);
    }
    showSettings();
}
// Written beside the old file first, so a crash cannot lose the presets.
bool saveSettings() {
    settings.look=lookStep;settings.fly=flyStep;
    const auto path=settingsPath(),fresh=path+Path{'.','n','e','w'};
    FILE* f=nullptr;
    if(path.empty()||!openFile(f,fresh,true)) return false;
    const bool wrote=fwrite(&settings,sizeof settings,1,f)==1;
    return !fclose(f) && wrote && replaceFile(fresh,path);
}

struct Native {
    vise_native_ctx_v1 c{};
    bool ok;
    Native(uint64_t hash,std::initializer_list<uint64_t> args) {
        c.size=sizeof c;
        for(auto a:args) c.args[c.arg_count++]=a;
        ok=host->invoke_native(host->ctx,hash,&c)==VISE_OK;
    }
};
// VISE has no ticks in Photo Mode, and natives work only in a tick. The player stands still
// there, so the place from the last tick before it is the right one.
std::mutex placeLock;
struct {Vec at;float heading;bool known;} place{};                  // the heading is in radians
std::atomic<ULONGLONG> placeTime{};
void rememberPlayer() {
    const Native ped(0x6471F11FF69D8A77,{});                              // PLAYER_PED_ID
    if(!ped.ok) return;
    const Native where(0x6C660BB25792A0F9,{ped.c.returns[0],ped.c.returns[1],0}); // GET_ENTITY_COORDS
    const Native facing(0x91D0AAF83DCF226A,{ped.c.returns[0],ped.c.returns[1]});  // GET_ENTITY_HEADING
    if(!where.ok||!facing.ok) return;
    const Vec at=get<Vec>(reinterpret_cast<const uint8_t*>(where.c.returns));
    const float heading=get<float>(reinterpret_cast<const uint8_t*>(facing.c.returns));
    if(!std::isfinite(at.x+at.y+at.z+heading)) return;
    std::lock_guard guard(placeLock);
    place={at,heading,true};placeTime=GetTickCount64();
}
bool playerPlace(Vec& at,float& heading) {
    std::lock_guard guard(placeLock);
    at=place.at;heading=place.heading;
    return place.known;
}
Vec turn(Vec v,float radians) {
    const float c=std::cos(radians),s=std::sin(radians);
    return {v.x*c-v.y*s,v.x*s+v.y*c,v.z};
}
// The natives take this lock around every light call.
struct ScriptLock {
    ScriptLock() {reinterpret_cast<void(GAME_CALL*)(void*)>(game+0x4B40)(game+0xAAD44E0);}
    ~ScriptLock() {reinterpret_cast<void(GAME_CALL*)(void*)>(game+0x4D9DAB0)(game+0xAAD44E0);}
};
uint8_t* lightManager() {
    auto manager=get<uint8_t*>(game+0xA02D000);
    return manager && get<uint32_t>(manager)?manager:nullptr;
}
float brightness(const uint8_t* light) {return get<float>(light+0x48);}
uint8_t* lightAt(uint8_t* manager,uint32_t i) {return get<uint8_t*>(manager+0x28)+i*lightSize;}

// Loaded lights are held against the game's own script. For a second after loading, a field that
// goes back to what it was before is set again. One that keeps going back belongs to a script
// that writes it every frame, and is held from then on. Any other new value is an edit by the
// player, and stays.
struct Field {uint8_t at,size;bool number;};
constexpr Field lightFields[]={{0x10,12,true},{0x20,12,true},{0x30,12,true},{0x40,1,false},{0x41,1,false},{0x42,1,false},{0x43,1,false},{0x44,1,false},
    {0x48,4,true},{0x4C,4,true},{0x50,4,true},{0x54,4,true},{0x58,4,true},{0x5C,4,true},{0x60,4,true},{0x64,4,true},{0x68,4,true},{0x6C,4,true},{0x70,4,true},{0x74,4,true},
    {0x78,4,false},{0x7C,1,false},{0x7D,1,false}};
struct HeldLight {uint32_t index;bool live,taken;ULONGLONG until;uint8_t want[lightSize],before[lightSize];int fights[std::size(lightFields)];};
struct {
    std::mutex lock;
    int count=0;
    ULONGLONG until=0;                   // end of the first second, 0 after it
    HeldLight lights[maxLights*2]{};
} hold;

bool sameField(const Field& f,const uint8_t* a,const uint8_t* b) {
    if(!f.number) return !memcmp(a+f.at,b+f.at,f.size);
    for(int i=0;i<f.size;i+=4) {
        const float x=get<float>(a+f.at+i),y=get<float>(b+f.at+i);
        if(!(std::fabs(x-y)<=1e-3f*std::max(1.f,std::fabs(y)))) return false;
    }
    return true;
}
// The Lighting menu keeps its own list, so it does not know the lights we add. When it asks the
// game for a new light, it gets one of ours, and from then on that slot edits it.
// Both lists are guarded by the script lock.
struct TakenLight {uint32_t index;uint8_t want[lightSize];};
std::vector<uint32_t> looseLights;                                    // loaded, in no slot of the menu
std::vector<TakenLight> takenLights;                                  // just handed to the menu
std::atomic<bool> anyLoose{};
using LightAdd=uint32_t(GAME_CALL*)(uint8_t* manager);
LightAdd addOriginal;
uint32_t GAME_CALL lightAdd(uint8_t* manager) {
    if(photoOpen() && manager==lightManager()) while(!looseLights.empty()) {
        const uint32_t i=looseLights.front();
        looseLights.erase(looseLights.begin());
        if(i>=get<uint32_t>(manager+0x24)||lightAt(manager,i)[lightFree]) continue;
        TakenLight taken{i,{}};
        memcpy(taken.want,lightAt(manager,i),lightSize);
        takenLights.push_back(taken);
        note("PhotoModeExtended: the menu took loaded light %u, %u left",i,unsigned(looseLights.size()));
        return i;
    }
    return addOriginal(manager);
}
void holdLights(uint8_t* manager) {
    std::lock_guard guard(hold.lock);
    if(!hold.count && !anyLoose) return;
    ScriptLock lock;
    if(!photoOpen()||!manager) {
        hold.count=0;hold.until=0;looseLights.clear();takenLights.clear();anyLoose=false;
        return;
    }
    const auto time=GetTickCount64();
    for(const auto& t:takenLights) {
        // The menu first gives a new light its usual values. Keep the loaded ones for a moment.
        auto h=std::find_if(hold.lights,hold.lights+hold.count,[&](const HeldLight& l){return l.index==t.index;});
        if(h==hold.lights+hold.count) {
            if(hold.count==int(std::size(hold.lights))) break;
            hold.count++;
        }
        *h={};h->index=t.index;h->live=h->taken=true;h->until=time+400;
        memcpy(h->want,t.want,lightSize);memcpy(h->before,t.want,lightSize);
    }
    takenLights.clear();
    anyLoose=!looseLights.empty();
    int kept=0,fought=0,lit=0;
    bool busy=false;
    for(int i=0;i<hold.count;i++) {
        auto& h=hold.lights[i];
        if(h.live && (h.index>=get<uint32_t>(manager+0x24) || lightAt(manager,h.index)[lightFree])) h.live=false;
        if(!h.live) continue;
        const auto light=lightAt(manager,h.index);
        const bool first=time<h.until;
        busy|=first;
        bool same=true,changed=false;
        for(size_t k=0;k<std::size(lightFields);k++) {
            const auto& f=lightFields[k];
            if(!sameField(f,light,h.want)) {
                if(first&&h.taken) memcpy(h.before+f.at,light+f.at,f.size);
                if(sameField(f,light,h.before) && (first||h.fights[k]>2)) {
                    memcpy(light+f.at,h.want+f.at,f.size);
                    h.fights[k]++;changed=true;
                } else if(h.taken && f.at==lightPosition && h.fights[k]>2) {
                    // Moved in the menu, which thinks it is elsewhere: move it as far from here.
                    const Vec by=get<Vec>(light+f.at)+get<Vec>(h.before+f.at)*-1,to=get<Vec>(h.want+f.at)+by;
                    memcpy(h.before+f.at,light+f.at,f.size);
                    memcpy(h.want+f.at,&to,f.size);memcpy(light+f.at,&to,f.size);
                    changed=true;
                } else {
                    memcpy(h.want+f.at,light+f.at,f.size);memcpy(h.before+f.at,light+f.at,f.size);
                    h.fights[k]=0;same=false;
                }
            }
            if(h.fights[k]>2) {busy=true;fought++;}
        }
        if(changed) light[lightChanged]=light[lightChanged+1]=1;
        kept+=same;lit+=light[lightVisible]&1;
        if(h.taken && !first && h.until) {
            int fields=0;for(int n:h.fights) fields+=n>2;
            note("PhotoModeExtended: light %u is in the menu, %d values held against its own",h.index,fields);
        }
        if(!first) h.until=0;
    }
    if(hold.until && time>=hold.until) {
        hold.until=0;
        note("PhotoModeExtended: a second after loading: %d of %d lights as loaded, %d on, %d values held against the game's script",kept,hold.count,lit,fought);
    }
    if(!busy) hold.count=0;
}

int lightsOn(const Preset& p) {
    int n=0;
    for(int i=0;i<p.count;i++) n+=p.lights[i].data[lightVisible-lightPosition]&1;
    return n;
}
void savePreset(Preset& p) {
    Preset made{};
    // Without the player's place the lights keep their spot on the map.
    const bool placed=playerPlace(made.player,made.heading);
    {
        ScriptLock lock;
        auto manager=lightManager();
        const uint32_t n=manager?get<uint32_t>(manager+0x24):0;
        for(uint32_t i=0;i<n && made.count<maxLights;i++) {
            const auto light=lightAt(manager,i);
            if(light[lightFree]) continue;
            auto& saved=made.lights[made.count++];
            memcpy(saved.data,light+lightPosition,sizeof saved.data);
            const Vec d=get<Vec>(saved.data)+made.player*-1;
            saved.near_=placed && d.x*d.x+d.y*d.y+d.z*d.z<200*200;
        }
        note("PhotoModeExtended: saving: light list %s, %u entries, %d used, player %s, heading %.2f",manager?"ready":"missing",n,made.count,placed?"known":"unknown",made.heading);
    }
    const int on=lightsOn(made);
    if(!made.count) return say("NO LIGHTS TO SAVE - ADD ONE IN LIGHTING FIRST");
    if(!on) return say("NO LIGHT IS ON - TURN ONE ON IN LIGHTING FIRST");
    p=made;
    presetCounts[&p-settings.presets]=on;
    char text[80];snprintf(text,sizeof text,"SAVED %d LIGHT%s",on,on==1?"":"S");
    say(saveSettings()?text:"SAVED UNTIL YOU QUIT - COULD NOT WRITE THE FILE");
}
void loadPreset(const Preset& p) {
    if(!p.count) return say("THIS PRESET IS EMPTY - SQUARE / X SAVES");
    Vec player;float heading;
    const bool placed=playerPlace(player,heading);
    std::lock_guard guard(hold.lock);
    ScriptLock lock;
    auto manager=lightManager();
    if(!manager) return say("OPEN LIGHTING ONCE, THEN LOAD");
    std::erase_if(looseLights,[&](uint32_t i){return i>=get<uint32_t>(manager+0x24)||lightAt(manager,i)[lightFree];});
    int used=0,added=0;
    hold.count=0;takenLights.clear();
    const auto until=GetTickCount64()+1000;
    auto put=[&](uint32_t i,bool fresh) {
        const auto light=lightAt(manager,i);
        auto h=hold.count<int(std::size(hold.lights))?&hold.lights[hold.count++]:nullptr;
        if(h) {*h={};h->index=i;h->live=true;h->until=until;memcpy(h->before,light,lightSize);}
        if(used<p.count) {
            auto saved=p.lights[used++];
            if(saved.near_ && placed) {
                const float by=heading-p.heading;
                Vec at=player+turn(get<Vec>(saved.data)+p.player*-1,by);
                memcpy(saved.data,&at,12);
                for(int axis:{0x10,0x20}) {                              // its two directions
                    Vec v=turn(get<Vec>(saved.data+axis),by);
                    memcpy(saved.data+axis,&v,12);
                }
            }
            memcpy(light+lightPosition,saved.data,sizeof saved.data);
        } else light[lightVisible]=0;
        light[lightChanged]=light[lightChanged+1]=1;
        if(h) {memcpy(h->want,light,lightSize);if(fresh) memcpy(h->before,light,lightSize);}
    };
    const uint32_t n=get<uint32_t>(manager+0x24);
    for(uint32_t i=0;i<n;i++) if(!lightAt(manager,i)[lightFree]) {
        if(const auto loose=std::find(looseLights.begin(),looseLights.end(),i);used>=p.count && loose!=looseLights.end()) {
            // One of ours from an earlier preset, and no longer needed: remove it as the game does.
            lightAt(manager,i)[lightFree]=lightAt(manager,i)[lightChanged+1]=1;
            looseLights.erase(loose);
        } else put(i,false);
    }
    while(used<p.count) {
        // The game's own "add light": reuses a free entry or grows the array.
        const uint32_t i=addOriginal(manager);
        if(i>=get<uint32_t>(manager+0x24)) break;
        put(i,true);added++;looseLights.push_back(i);
    }
    hold.until=until;
    std::sort(looseLights.begin(),looseLights.end());
    anyLoose=!looseLights.empty();
    note("PhotoModeExtended: loading: %d of %d lights set, %d of them added, %u entries before, player %s, turned %.2f",used,p.count,added,n,placed?"known":"unknown",heading-p.heading);
    const int on=lightsOn(p);
    const int loose=int(looseLights.size());
    char text[120];
    if(loose) snprintf(text,sizeof text,"LOADED %d LIGHT%s - FILL %d EMPTY SLOT%s IN LIGHTING TO EDIT",on,on==1?"":"S",loose,loose==1?"":"S");
    else snprintf(text,sizeof text,"LOADED %d LIGHT%s",on,on==1?"":"S");
    say(text);
}
void doLightJob() {
    if(const int job=photoOpen()?lightJob.exchange(jobNone):jobNone) {
        auto& preset=settings.presets[presetSlot];
        if(job==jobSave) savePreset(preset); else loadPreset(preset);
    }
}

// The game turns the light array into real lights here, once a frame, lights or not. Changes made
// just before it are always seen, whatever its script wrote earlier in the frame.
std::mutex workLock;
std::atomic<ULONGLONG> lightsApplied{};
using LightsApply=void(GAME_CALL*)(uint8_t* manager);
LightsApply lightsOriginal;
void GAME_CALL lightsApply(uint8_t* manager) {
    lightsApplied=GetTickCount64();
    if(std::unique_lock guard(workLock,std::try_to_lock);guard) doLightJob();
    holdLights(lightManager());
    lightsOriginal(manager);
}

// Takes the plain photo first, then the zoomed-in tiles, and saves the joined picture.
constexpr int shotCountdownSeconds=4;
struct ShotEnd {
    ~ShotEnd() {stage.end();shotStage=shotNone;}
};
bool shotStopped() {return shotCancel||!photoOpen();}
// Waits until the picture holds still: a zoomed view needs a moment to sharpen and load detail.
bool steady(shot::Window& window,hires::Image& out) {
    const auto from=GetTickCount64();
    while(!stage.ready()) {if(shotStopped()||GetTickCount64()-from>3000) return false;Sleep(2);}
    hires::Image last;
    for(Sleep(450);;Sleep(120)) {
        if(shotStopped()||!window.read(out)) return false;
        if(last.w==out.w && last.h==out.h) {
            uint64_t sum=0;size_t n=0;
            for(size_t i=1;i<out.data.size();i+=52,n++) sum+=std::abs(int(out.data[i])-int(last.data[i]));
            if(sum<n/2 || GetTickCount64()-from>2500) return true;    // film grain never holds still
        }
        std::swap(last,out);
    }
}
// Zooming in makes the game's lens blur grow, like a real lens: parts of the scene that look sharp
// on the screen would be blurred in the tiles. So the tiles are taken with the least blur the lens
// has. Which setting that is, the pictures tell. The plain photo still has the player's own blur.
bool clearestLens(shot::Window& window,int scale) {
    static std::atomic<Lens> found{};
    if(const Lens known=found;known.aperture>=0||known.last>=0) {shotLens=known;return true;}
    const Lens own=playerLens;
    const float edge=1-.9f/float(scale);
    const hires::Aim views[]={{-edge*.6f,-edge},{edge*.6f,0}};         // the ground close by, and further off
    hires::Image usual[2],now;
    auto look=[&](Lens lens,hires::Aim at,hires::Image& out) {shotLens=lens;stage.look(at);return steady(window,out);};
    for(int i=0;i<2;i++) if(!look({},views[i],usual[i])) return false;
    Lens best;float most=.02f;
    auto attempt=[&](Lens lens) {
        float gain=0;
        for(int i=0;i<2;i++) {
            if(!look(lens,views[i],now)) return false;
            gain+=hires::sharper(now,usual[i])/2;
            shotProgress=shotProgress+.015f;
        }
        note("PhotoModeExtended: lens %.2f %.2f instead of %.2f %.2f: detail %+.3f",lens.aperture,lens.last,own.aperture,own.last,gain);
        if(gain>most) {most=gain;best=lens;}
        return true;
    };
    for(float a:{1.f,0.f}) if(std::fabs(own.aperture-a)>.02f && !attempt({a,-1})) return false;
    const float kept=best.aperture;
    for(float l:{0.f,1.f}) if(std::fabs(own.last-l)>.02f && !attempt({kept,l})) return false;
    note("PhotoModeExtended: lens for the parts: %.2f %.2f",best.aperture,best.last);
    found=best;shotLens=best;
    return true;
}
void takePhoto() {
    const int scale=shotScale;
    const ShotEnd atEnd;
    for(const auto from=GetTickCount64();GetTickCount64()-from<shotCountdownSeconds*1000;Sleep(20)) if(shotStopped()) return say("PHOTO CANCELLED");
    const HWND handle=shot::gameWindow();
    if(!handle) return say("PHOTO FAILED - NO GAME WINDOW");
    shot::Window window(handle);
    RECT client{};GetClientRect(handle,&client);
    if(client.right<64||client.bottom<64) return say("PHOTO FAILED - NO GAME WINDOW");
    shotStage=shotTiles;
    stage.begin(float(client.right)/float(client.bottom),scale);
    hires::Image photo;
    auto give=[&](const char* why) {say(shotCancel?"PHOTO CANCELLED":!photoOpen()?"PHOTO STOPPED - PHOTO MODE CLOSED":why);};
#ifdef _WIN32
    std::optional<progress::Window> card;                             // the original size takes no time
    if(scale>1) card.emplace(handle,shotProgress,device==devKeys?L"R":device==devSony?L"O":L"B");
#endif
    if(!steady(window,photo)) return give("PHOTO FAILED - NO PICTURE FROM THE GAME WINDOW");
    shotProgress=.02f;
    if(scale>1 && !clearestLens(window,scale)) return give("PHOTO FAILED - THE WINDOW CHANGED");
    const auto where=scale>1?hires::aims(scale):std::vector<hires::Aim>{};     // original size: the plain photo is all
    std::vector<hires::Image> tiles(where.size());
    const float begun=shotProgress;
    for(size_t i=0;i<where.size();i++) {
        shotProgress=begun+(.6f-begun)*float(i)/float(where.size());
        stage.look(where[i]);
        if(!steady(window,tiles[i])||tiles[i].w!=photo.w||tiles[i].h!=photo.h) return give("PHOTO FAILED - THE WINDOW CHANGED");
    }
    const float tall=std::tan(stage.fov()*3.14159265f/360),wide=tall*float(client.right)/float(client.bottom);
    stage.end();
    shotProgress=.6f;
#ifdef _WIN32
    card.reset();
#endif
    shotStage=shotSaving;
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    const auto from=GetTickCount64();
    float score=0,seenPart=0;
    for(size_t i=0;i<tiles.size();i++) {
        const auto m=hires::settle(tiles[i],photo,where[i],wide,tall,scale);
        score+=m.score*m.share;seenPart+=m.share;
        shotProgress=.6f+.15f*float(i+1)/float(tiles.size());
        note("PhotoModeExtended: photo part %d of %d: match %.2f, detail in %.0f%%, used %.0f%%, brightness x%.2f",int(i)+1,int(tiles.size()),m.score,m.share*100,m.used*100,m.gain);
    }
    // A plain photo is better than a wrong one.
    const bool fits=scale==1||seenPart<.01f*float(tiles.size())||score/seenPart>.3f;
    std::atomic<int> rowsDone{};std::atomic<bool> joined{};
    const float all=float(photo.h*scale);
    std::thread watch([&]{while(!joined) {shotProgress=.75f+.15f*float(rowsDone)/all;Sleep(50);}});
    struct Joining {std::atomic<bool>& joined;std::thread& watch;~Joining() {joined=true;watch.join();}};
    hires::Image made;
    {const Joining until{joined,watch};made=fits&&scale>1?hires::join(tiles,photo,where,wide,tall,scale,&rowsDone):std::move(photo);}
    shotProgress=.95f;
    const auto path=shot::newFile(fits?scale:1);
    if(path.empty()||!shot::writePng(path,made)) return say("PHOTO FAILED - COULD NOT WRITE THE FILE");
    note("PhotoModeExtended: photo %dx%d, field of view %.1f, match %.2f, put together in %.1f s",made.w,made.h,stage.fov(),seenPart>0?score/seenPart:0.f,float(GetTickCount64()-from)/1000);
    char text[96];
    snprintf(text,sizeof text,fits?"PHOTO SAVED  %d X %d":"PARTS DID NOT LINE UP - SAVED AT %d X %d",made.w,made.h);
    say(text);
    if(!fits) return;
    shotProgress=1;doneWide=made.w;doneHigh=made.h;shotDone=GetTickCount64();
#ifdef _WIN32
    static const auto sound=sting::make();                           // played from here, so it must stay
    if(!PlaySoundW(reinterpret_cast<LPCWSTR>(sound.data()),nullptr,SND_MEMORY|SND_ASYNC|SND_NODEFAULT)) note("PhotoModeExtended: could not play the sound");
#endif
}
void startPhoto() {
    shotCancel=false;shotProgress=0;shotDone=0;shotStart=GetTickCount64();shotStage=shotCountdown;
    try {
        std::thread([] {
            try {
                shot::keepLoaded();
                takePhoto();
#ifdef _WIN32
            } catch(const winrt::hresult_error& e) {
                note("PhotoModeExtended: Windows capture error %08X",unsigned(e.code().value));
                say("PHOTO FAILED - WINDOWS COULD NOT CAPTURE THE GAME");
#endif
            } catch(const std::exception& e) {
                note("PhotoModeExtended: photo error %s",e.what());
                say("PHOTO FAILED - OUT OF MEMORY?");
            }
        }).detach();                                                 // VISE never unloads a module with hooks
    } catch(const std::exception&) {shotStage=shotNone;say("PHOTO FAILED - COULD NOT START");}
}

// Everything below runs on the overlay's thread and calls nothing in the game.
struct Pen {
    const vise_draw_api_v1* draw;
    float unit,alpha=1;
    bool sharp;
    explicit Pen(const vise_draw_api_v1* d):draw(d),unit(d->viewport_height/1440),
        sharp(d->size>=offsetof(vise_draw_api_v1,measure_text_px)+sizeof(void*) && d->draw_text_px) {}
    void box(float x,float y,float w,float h,float shade,float a,float round=0) const {
        draw->draw_rect(draw->ctx,x,y,w,h,shade,shade,shade,a*alpha,round);
    }
    void text(float x,float y,const char* words,float px,float shade,int align) const {
        if(sharp) draw->draw_text_px(draw->ctx,x,y,view(words),px,VISE_TEXT_WEIGHT_BOLD,shade,shade,shade,alpha,align);
        else draw->draw_text(draw->ctx,x,y,view(words),px/16,shade,shade,shade,alpha,align);
    }
};

// Pictures of buttons, drawn from boxes and lines. A row of them is written as words: "MENU + RB".
// Names of controller buttons are the Xbox ones; the picture follows the device in use.
struct Color {float r,g,b;};
struct Glyphs {
    const Pen& pen;float s;int dev;                                    // s: height
    Glyphs(const Pen& p,float size,int d):pen(p),s(size),dev(d) {}
    void line(float x1,float y1,float x2,float y2,Color c,float wide) const {
        if(pen.draw->draw_line) pen.draw->draw_line(pen.draw->ctx,x1,y1,x2,y2,c.r,c.g,c.b,pen.alpha,wide);
    }
    void box(float x,float y,float w,float h,Color c,float round=0) const {pen.draw->draw_rect(pen.draw->ctx,x,y,w,h,c.r,c.g,c.b,pen.alpha,round);}
    void framed(float x,float y,float w,float h,Color c,float round) const {box(x,y,w,h,c,round);}
    void word(float x,float y,float w,const char* t,Color c,float px) const {
        if(pen.sharp) pen.draw->draw_text_px(pen.draw->ctx,x+w/2,y+s/2-px*.62f,view(t),px,VISE_TEXT_WEIGHT_BOLD,c.r,c.g,c.b,pen.alpha,VISE_TEXT_ALIGN_CENTER);
        else pen.draw->draw_text(pen.draw->ctx,x+w/2,y+s/2-px*.62f,view(t),px/16,c.r,c.g,c.b,pen.alpha,VISE_TEXT_ALIGN_CENTER);
    }
    static bool is(const std::string& t,std::initializer_list<const char*> of) {return std::any_of(of.begin(),of.end(),[&](const char* o){return t==o;});}
    // The words on a button; nothing for one that is a picture.
    std::string name(const std::string& t) const {
        if(dev==devSony) {
            if(t=="LB") return "L1";
            if(t=="RB") return "R1";
            if(t=="LT") return "L2";
            if(t=="RT") return "R2";
            if(t=="LSB") return "L3";
            if(t=="RSB") return "R3";
        }
        if(t=="LSB") return "LS";
        if(t=="RSB") return "RS";
        return t;
    }
    float width(const std::string& t) const {
        if(is(t,{"+","/"})) return s*.62f;
        if(dev==devKeys) return t.size()<2||is(t,{"UP","DOWN","LEFT","RIGHT"})?s:s*.55f+float(t.size())*s*.36f;
        return is(t,{"LB","RB","LT","RT"})?s*1.3f:s;
    }
    void arrow(float x,float y,const std::string& t,Color c) const {   // in a square of side s
        const float m=x+s/2,n=y+s/2,a=s*.24f,w=s*.1f;
        const float dx=t=="LEFT"?-1.f:t=="RIGHT"?1.f:0.f,dy=t=="UP"?-1.f:t=="DOWN"?1.f:0.f;
        line(m-dx*a,n-dy*a,m+dx*a,n+dy*a,c,w);
        for(float k:{-1.f,1.f}) line(m+dx*a,n+dy*a,m+dy*a*k*.8f+dx*a*.1f,n+dx*a*k*.8f+dy*a*.1f,c,w);
    }
    void one(float x,float y,const std::string& t) const {
        constexpr Color white{1,1,1},black{0,0,0},grey{.45f,.45f,.48f};
        const float w=width(t),m=x+w/2,n=y+s/2,lw=s*.09f;
        if(is(t,{"+","/"})) return pen.text(m,n-s*.7f*.62f,t.c_str(),s*.7f,.85f,VISE_TEXT_ALIGN_CENTER);
        if(dev==devKeys) {                                             // a key cap
            framed(x,y,w,s,white,s*.16f);
            if(is(t,{"UP","DOWN","LEFT","RIGHT"})) return arrow(x,y,t,black);
            return word(x,y,w,t.c_str(),black,s*.58f);
        }
        if(t=="DV"||t=="DH") {                                         // D-pad: the arms that count are white
            const float a=s*.34f;
            const Color v=t=="DV"?white:grey,h=t=="DH"?white:grey;
            box(m-a/2,y,a,s,v,s*.06f);box(x,n-a/2,s*.33f,a,h,s*.06f);box(x+s*.67f,n-a/2,s*.33f,a,h,s*.06f);
            return box(m-a/2,n-a/2,a,a,grey);
        }
        if(t=="LS"||t=="RS") {                                         // a stick seen from above
            framed(x,y,s,s,grey,s/2);box(x+s*.13f,y+s*.13f,s*.74f,s*.74f,white,s*.37f);
            return word(x,y,s,t=="LS"?"L":"R",black,s*.6f);
        }
        if(t=="VIEW"||t=="MENU") {
            if(dev==devSony) {                                         // Create and Options: small upright buttons
                const float bw=s*.34f,bh=s*.62f;
                framed(m-bw/2,y+s*.38f,bw,bh,white,bw/2);
                if(t=="MENU") for(int i=0;i<3;i++) line(m-s*.2f,y+s*(.04f+i*.1f),m+s*.2f,y+s*(.04f+i*.1f),white,s*.055f);
                else for(int i=-1;i<=1;i++) line(m+i*s*.13f,y+s*.27f,m+i*s*.24f,y+s*(i?.06f:.0f),white,s*.07f);
                return;
            }
            framed(x,y,s,s,white,s/2);
            if(t=="MENU") for(int i=-1;i<=1;i++) box(x+s*.26f,n+i*s*.17f-s*.04f,s*.48f,s*.08f,black);
            else {
                box(x+s*.24f,y+s*.26f,s*.34f,s*.3f,black);box(x+s*.31f,y+s*.33f,s*.2f,s*.16f,white);
                box(x+s*.4f,y+s*.42f,s*.36f,s*.32f,white);box(x+s*.43f,y+s*.45f,s*.33f,s*.29f,black);box(x+s*.5f,y+s*.52f,s*.19f,s*.15f,white);
            }
            return;
        }
        if(is(t,{"A","B","X","Y"})) {
            framed(x,y,s,s,white,s/2);
            if(dev==devXbox) return word(x,y,s,t.c_str(),black,s*.6f);
            const float a=s*.2f;
            if(t=="A") {line(m-a,n-a,m+a,n+a,black,lw);line(m-a,n+a,m+a,n-a,black,lw);}
            else if(t=="B") {box(x+s*.24f,y+s*.24f,s*.52f,s*.52f,black,s*.26f);box(x+s*.33f,y+s*.33f,s*.34f,s*.34f,white,s*.17f);}
            else if(t=="X") {box(m-a,n-a,2*a,2*a,black);box(m-a+lw,n-a+lw,2*(a-lw),2*(a-lw),white);}
            else {const float top=n-a*1.2f,low=n+a*.8f;
                line(m,top,m+a*1.15f,low,black,lw);line(m+a*1.15f,low,m-a*1.15f,low,black,lw);line(m-a*1.15f,low,m,top,black,lw);}
            return;
        }
        if(is(t,{"LSB","RSB"})) framed(x,y,s,s,white,s/2);
        else framed(x,y+s*.05f,w,s*.9f,white,s*.2f);
        word(x,y,w,name(t).c_str(),black,s*.56f);
    }
    template<class F> void each(const char* row,F f) const {
        for(const char* at=row;*at;) {
            const char* end=at;while(*end&&*end!=' ') end++;
            f(std::string(at,end));at=*end?end+1:end;
        }
    }
    float gap() const {return s*.16f;}
    float length(const char* row) const {float w=-gap();each(row,[&](const std::string& t){w+=width(t)+gap();});return w;}
    void row(float x,float y,const char* words) const {each(words,[&](const std::string& t){one(x,y,t);x+=width(t)+gap();});}
};

// The look of the game's own Photo Mode menu, measured from a picture of it: a dark blue sheet, solid
// at the left and see-through at the right, a white row for the choice, and pink for bars.
constexpr Color night{.125f,.129f,.172f},pink{.988f,.541f,.702f};
bool hasCanvas(const vise_draw_api_v1* d) {
    return d->size>=offsetof(vise_draw_api_v1,destroy_canvas)+sizeof(void*) && d->create_canvas && d->update_canvas && d->draw_canvas && d->destroy_canvas;
}
// Solid up to a part of its width, then fading.
void sheet(const Pen& pen,float x,float y,float w,float h,Color c,float solid,float end,float until) {
    const auto d=pen.draw;
    if(d->size>=offsetof(vise_draw_api_v1,draw_rect_gradient)+sizeof(void*) && d->draw_rect_gradient) {
        x=std::floor(x);y=std::floor(y);w=std::floor(w);h=std::floor(h);  // so that the two halves meet
        const float cut=std::floor(w*until);
        d->draw_rect(d->ctx,x,y,cut,h,c.r,c.g,c.b,solid*pen.alpha,0);
        d->draw_rect_gradient(d->ctx,x+cut,y,w-cut,h,c.r,c.g,c.b,solid*pen.alpha,c.r,c.g,c.b,end*pen.alpha,VISE_GRADIENT_HORIZONTAL);
    } else d->draw_rect(d->ctx,x,y,w,h,c.r,c.g,c.b,(solid+end)/2*pen.alpha,0);
}
void helpBox(const Pen& pen,float x,float y,float w,float h) {sheet(pen,std::floor(x),std::floor(y),w,h,night,.97f,.55f,.42f);}
// "FLY SPEED  6 M/S" as "Fly speed  6 m/s".
std::string gentle(const char* words) {
    std::string out(words);
    bool first=true;
    for(char& c:out) if(c>='A'&&c<='Z') {if(!first) c=char(c-'A'+'a');first=false;}
    return out;
}
void put(const Pen& pen,float x,float y,const char* words,float px,int align,float shade=.92f,int weight=VISE_TEXT_WEIGHT_REGULAR) {
    if(pen.sharp) pen.draw->draw_text_px(pen.draw->ctx,x,y,view(words),px,weight,shade,shade,shade,pen.alpha,align);
    else pen.draw->draw_text(pen.draw->ctx,x,y,view(words),px/16,shade,shade,shade,pen.alpha,align);
}
float wide(const Pen& pen,const char* words,float px) {
    float w=0,h=0;
    if(pen.sharp && pen.draw->measure_text_px) pen.draw->measure_text_px(pen.draw->ctx,view(words),px,VISE_TEXT_WEIGHT_REGULAR,&w,&h);
    return w>0?w:float(strlen(words))*px*.5f;
}
// One line in a box of its own, in the middle of the screen: words, and buttons as "#MENU + RB".
void lineBox(const Pen& pen,float y,const std::vector<std::string>& parts) {
    const float u=pen.unit,px=28*u,space=14*u;
    const Glyphs glyphs(pen,36*u,device);
    auto size=[&](const std::string& p){return p[0]=='#'?glyphs.length(p.c_str()+1):wide(pen,p.c_str(),px);};
    float w=52*u-space;for(const auto& p:parts) w+=size(p)+space;
    float x=(pen.draw->viewport_width-w)/2;
    helpBox(pen,x,y,w,60*u);x+=26*u;
    for(const auto& p:parts) {
        if(p[0]=='#') glyphs.row(x,y+12*u,p.c_str()+1);
        else put(pen,x,y+13*u,p.c_str(),px,VISE_TEXT_ALIGN_LEFT);
        x+=size(p)+space;
    }
}
// The photo being put together, and done. While its parts are taken, progress.h shows the same card.
void drawCard(Pen pen,bool done) {
    static float shown=0;
    const float target=shotProgress;
    shown=target<shown?target:shown+(target-shown)*.08f;if(done) shown=1;
    if(done) pen.alpha=std::clamp((6000-float(GetTickCount64()-shotDone.load()))/600,0.f,1.f);
    const float u=pen.unit,w=600*u,h=172*u,x=(pen.draw->viewport_width-w)/2,y=(pen.draw->viewport_height-h)/2,in=28*u;
    helpBox(pen,x,y,w,h);
    char text[48];
    if(done) snprintf(text,sizeof text,"%d x %d",doneWide.load(),doneHigh.load());
    else snprintf(text,sizeof text,"%.0f%%",shown*100);
    put(pen,x+in,y+22*u,done?"RENDERING DONE":"RENDERING PHOTO",28*u,VISE_TEXT_ALIGN_LEFT,.98f,VISE_TEXT_WEIGHT_BOLD);
    put(pen,x+w-in,y+22*u,text,28*u,VISE_TEXT_ALIGN_RIGHT,.98f,VISE_TEXT_WEIGHT_BOLD);
    const Glyphs shapes(pen,1,devKeys);
    const float by=y+72*u,bh=14*u,bw=w-2*in,knob=5*u,at=x+in+(bw-knob)*shown;
    pen.box(x+in,by,bw,bh,.98f,.27f);shapes.box(x+in,by,bw*shown,bh,pink);
    shapes.box(at-2*u,by-5*u,knob+4*u,bh+10*u,night);shapes.box(at,by-3*u,knob,bh+6*u,pink);
    put(pen,x+in,y+112*u,done?"Saved in Pictures\\Photo Mode Recontinued":"Putting the parts together",23*u,VISE_TEXT_ALIGN_LEFT);
}
#ifndef _WIN32
constexpr float logoShape=800.f/169;
#endif
void drawLogo(const Pen& pen,float x,float y,float w) {
#ifdef _WIN32
    static uint32_t id=0;static ULONGLONG tried=0;                      // only the overlay's thread comes here
    const auto d=pen.draw;
    if(hasCanvas(d)) {
        if(!id && (!tried || GetTickCount64()-tried>2000)) {
            tried=GetTickCount64();
            try {
                std::vector<uint8_t> pixels;int pw=0,ph=0;
                if(shot::readPng(logoPng,sizeof logoPng,pixels,pw,ph) && (id=d->create_canvas(d->ctx,uint32_t(pw),uint32_t(ph)))!=0
                    && !d->update_canvas(d->ctx,id,pixels.data(),pixels.size(),uint32_t(pw)*4)) {d->destroy_canvas(d->ctx,id);id=0;}
            } catch(const std::exception&) {}
        }
        if(id && d->draw_canvas(d->ctx,id,x,y,w,w/logoShape,1,1,1,pen.alpha)) return;
    }
#endif
    put(pen,x+8*pen.unit,y+w/logoShape*.3f,"Photo Mode Recontinued",w*.075f,VISE_TEXT_ALIGN_LEFT,1,VISE_TEXT_WEIGHT_BOLD);
}

// The controls: always there while Photo Mode is open, until the player hides them.
struct Hint {const char* words;const char* pad;const char* key;const char* below[2]={};};
constexpr const char* moreWords="Change weather and time, render up to 4K and more";
constexpr Hint hideHint{"Hide these controls","LSB + RSB","ALT + H"};
void drawPanel(Pen pen) {
    const float u=pen.unit,edge=pen.draw->viewport_width-36*u,top=36*u;
    const int dev=device;
    if(panelHidden) {
        const float age=float(GetTickCount64()-panelTime.load())/1000;
        pen.alpha=std::clamp(4-age,0.f,1.f);
        if(pen.alpha<=0) return;
        const Glyphs glyphs(pen,34*u,dev);
        const char* with=dev==devKeys?hideHint.key:hideHint.pad;
        const float w=glyphs.length(with)+wide(pen,"Show controls",26*u)+66*u;
        helpBox(pen,edge-w,top,w,62*u);
        glyphs.row(edge-w+24*u,top+14*u,with);
        return put(pen,edge-24*u,top+15*u,"Show controls",26*u,VISE_TEXT_ALIGN_RIGHT);
    }
    static constexpr Hint orbit[]={{"Use Photo Mode Recontinued controls","VIEW","V",{"The in-game Photo Mode menu will be disabled,","but all GTA 6 Photo Mode effects still apply."}},
        {"More settings","MENU + RB","T",{moreWords}},hideHint};
    static constexpr Hint fly[]={{"Use GTA 6 Photo Mode controls","VIEW","V",{"Turns the in-game Photo Mode menu back on."}},{"Move","LS","W A S D"},{"Look","RS","UP DOWN LEFT RIGHT"},{"Up / down","RT / LT","SPACE / CTRL"},
        {"Fast","LSB","SHIFT"},{"Fly speed","LB / RB","1 / 2"},{"Zoom","DV","Z / C"},{"Roll","DH","Q / E"},{"Reset zoom and roll","RSB","X"},
        {"More settings","MENU + RB","T",{moreWords}},hideHint};
    const bool flying=freeCamera.load();
    const Hint* rows=flying?fly:orbit;const int count=int(flying?std::size(fly):std::size(orbit));
    // The logo at the top left, a faint line under it, some room, and the controls.
    const float w=620*u,x=edge-w,logoWide=440*u,logoHigh=logoWide/logoShape,first=20*u+logoHigh+72*u,step=48*u,small=28*u;
    float high=first+14*u;
    for(int i=0;i<count;i++) {high+=step;for(auto t:rows[i].below) high+=t?small:0;if(rows[i].below[0]) high+=12*u;}
    helpBox(pen,x,top,w,high);
    if(tabOpen) pen.alpha=.45f;                                        // the buttons are the other box's for now
    {
        const Glyphs glyphs(pen,34*u,dev);
        float y=top+first;
        for(int i=0;i<count;i++) {
            const char* with=dev==devKeys?rows[i].key:rows[i].pad;
            glyphs.row(edge-28*u-glyphs.length(with),y,with);
            put(pen,x+28*u,y+34*u/2-26*u*.62f,rows[i].words,26*u,VISE_TEXT_ALIGN_LEFT);
            y+=step;
            for(auto t:rows[i].below) if(t) {put(pen,x+28*u,y-9*u,t,22*u,VISE_TEXT_ALIGN_LEFT,.72f);y+=small;}
            if(rows[i].below[0]) y+=12*u;
        }
    }
    pen.alpha=1;
    drawLogo(pen,x+16*u,top+20*u,logoWide);
    const float under=top+20*u+logoHigh+4*u;
    pen.alpha=.42f;
    put(pen,x+30*u,under,"by mhsndphlvii",20*u,VISE_TEXT_ALIGN_LEFT,1);
    put(pen,x+30*u+wide(pen,"by mhsndphlvii",20*u)+16*u,under,PME_VERSION,20*u,VISE_TEXT_ALIGN_LEFT,1);
    pen.alpha=1;
    const char* state=!flying?"GTA 6 controls":fast||fastKey?"Flying fast":"Flying";
    put(pen,edge-28*u,under-2*u,state,22*u,VISE_TEXT_ALIGN_RIGHT,1,VISE_TEXT_WEIGHT_BOLD);
}

// Said once after switching to the free camera.
void drawSwitched(const Pen& pen) {
    const float u=pen.unit,w=800*u,x=(pen.draw->viewport_width-w)/2,y=pen.draw->viewport_height*.14f,in=28*u;
    helpBox(pen,x,y,w,196*u);
    put(pen,x+in,y+18*u,"Using Photo Mode Recontinued controls",28*u,VISE_TEXT_ALIGN_LEFT,.98f,VISE_TEXT_WEIGHT_BOLD);
    put(pen,x+in,y+60*u,"The in-game Photo Mode menu is disabled,",24*u,VISE_TEXT_ALIGN_LEFT);
    put(pen,x+in,y+91*u,"but all GTA 6 Photo Mode effects still apply.",24*u,VISE_TEXT_ALIGN_LEFT);
    const Glyphs glyphs(pen,34*u,device);
    const char* with=device==devKeys?"V":"VIEW";
    glyphs.row(x+in,y+142*u,with);
    put(pen,x+in+glyphs.length(with)+12*u,y+144*u,"Back to GTA 6 Photo Mode controls",24*u,VISE_TEXT_ALIGN_LEFT);
}
// A small line drawing for each row of More settings, in the colour of its words.
void drawIcon(const Pen& pen,float x,float y,float s,int row,float shade) {
    const Glyphs g(pen,s,devKeys);const Color c{shade,shade,shade};const float w=s*.085f;
    auto line=[&](float x1,float y1,float x2,float y2){g.line(x+x1*s,y+y1*s,x+x2*s,y+y2*s,c,w);};
    auto dot=[&](float cx,float cy,float r){g.box(x+(cx-r)*s,y+(cy-r)*s,2*r*s,2*r*s,c,r*s);};
    // Part of an ellipse, in degrees; 0 is right and 90 is down.
    auto arc=[&](float cx,float cy,float rx,float ry,float from,float to) {
        const int n=std::max(4,int((to-from)/18));
        for(int i=0;i<n;i++) {
            const float step=(to-from)/float(n),a=(from+step*(float(i)-.06f))/57.29578f,b=(from+step*(float(i)+1.06f))/57.29578f;
            line(cx+rx*std::cos(a),cy+ry*std::sin(a),cx+rx*std::cos(b),cy+ry*std::sin(b));
        }
    };
    switch(row) {
        case rowLights:                                                // a light bulb
            arc(.5f,.37f,.29f,.29f,125,415);line(.335f,.6f,.36f,.72f);line(.665f,.6f,.64f,.72f);
            line(.34f,.74f,.66f,.74f);line(.4f,.9f,.6f,.9f);break;
        case rowLook:                                                  // an eye
            arc(.5f,.78f,.54f,.54f,212,328);arc(.5f,.22f,.54f,.54f,32,148);dot(.5f,.5f,.14f);break;
        case rowFly:                                                   // a paper plane
            line(.07f,.47f,.93f,.09f);line(.93f,.09f,.63f,.91f);line(.63f,.91f,.43f,.59f);line(.43f,.59f,.07f,.47f);line(.43f,.59f,.93f,.09f);break;
        case rowTime:arc(.5f,.5f,.41f,.41f,0,360);line(.5f,.24f,.5f,.54f);line(.48f,.52f,.69f,.63f);break;
        case rowWeather:                                               // the sun behind a cloud
            arc(.36f,.35f,.17f,.17f,140,335);line(.36f,.02f,.36f,.1f);line(.03f,.35f,.11f,.35f);line(.13f,.12f,.185f,.175f);line(.59f,.12f,.535f,.175f);
            dot(.3f,.72f,.17f);dot(.56f,.6f,.23f);dot(.8f,.73f,.16f);g.box(x+.3f*s,y+.7f*s,.5f*s,.19f*s,c);break;
        case rowWet:                                                   // a drop
            arc(.5f,.63f,.29f,.29f,-28,208);line(.5f,.06f,.756f,.5f);line(.5f,.06f,.244f,.5f);break;
        case rowWorld:                                                 // a globe
            arc(.5f,.5f,.41f,.41f,0,360);arc(.5f,.5f,.18f,.41f,0,360);line(.1f,.5f,.9f,.5f);break;
        case rowPhoto:                                                 // a camera
            line(.05f,.27f,.33f,.27f);line(.33f,.29f,.4f,.13f);line(.38f,.13f,.62f,.13f);line(.6f,.13f,.67f,.29f);line(.67f,.27f,.95f,.27f);
            line(.95f,.23f,.95f,.87f);line(.99f,.85f,.01f,.85f);line(.05f,.87f,.05f,.23f);arc(.5f,.55f,.17f,.17f,0,360);break;
    }
}
void drawTab(Pen pen) {
    const float u=pen.unit,w=860*u,x=pen.draw->viewport_width/2-w/2,h=(84+rowCount*56+14+124)*u,y=pen.draw->viewport_height*.94f-h;
    helpBox(pen,x,y,w,h);
    const int dev=device;const bool typing=dev==devKeys;
    const Glyphs glyphs(pen,34*u,dev);
    put(pen,x+30*u,y+22*u,"MORE SETTINGS",32*u,VISE_TEXT_ALIGN_LEFT,1,VISE_TEXT_WEIGHT_BOLD);
    put(pen,x+30*u+wide(pen,"MORE SETTINGS",32*u)*1.1f+12*u,y+31*u,moreWords,22*u,VISE_TEXT_ALIGN_LEFT,.75f);

    char values[rowCount][48];
    const int slot=presetSlot,count=presetCounts[slot];
    if(count) snprintf(values[rowLights],48,"%d  (%d light%s)",slot+1,count,count==1?"":"s");
    else snprintf(values[rowLights],48,"%d  (empty)",slot+1);
    snprintf(values[rowLook],48,"%d%%",lookSteps[lookStep]);
    snprintf(values[rowFly],48,"%g m/s",flySteps[flyStep]);
    const int scale=shotScale;
    char times[12]="Original";if(scale>1) snprintf(times,sizeof times,"%dx",scale);
    snprintf(values[rowPhoto],48,"%s  (%d x %d)",times,int(pen.draw->viewport_width)*scale,int(pen.draw->viewport_height)*scale);
    const int clock=timeWant,own=ownMinutes;
    if(clock>=0) snprintf(values[rowTime],48,"%02d:%02d",clock/2,clock%2*30);
    else if(own>=0) snprintf(values[rowTime],48,"As in the game  (%02d:%02d)",own/60,own%60);
    else snprintf(values[rowTime],48,"Not available");
    const bool anyWeather=std::any_of(std::begin(weatherHash),std::end(weatherHash),[](const auto& h){return h!=0;});
    snprintf(values[rowWeather],48,"%s",anyWeather?weathers[weatherWant].words:"Not available");
    for(int i=0;i<rowCount;i++) if(announced(i)) snprintf(values[i],48,"Coming soon");
    constexpr const char* names[rowCount]={"Light preset","Look sensitivity","Fly speed","Time of day","Weather","Wet ground and puddles","Moving world, frozen player","Render photo"};
    const int chosen=tabRow;
    for(int i=0;i<rowCount;i++) {
        const bool photo=i==rowPhoto;                                  // stands out, chosen or not
        const float ry=y+(84+i*56+(photo?14:0))*u,shade=photo?1.f:i==chosen?.13f:announced(i)?.6f:.92f;
        const int weight=i==chosen||photo?VISE_TEXT_WEIGHT_BOLD:VISE_TEXT_WEIGHT_REGULAR;
        if(photo) {
            sheet(pen,x+14*u,ry,w-28*u,54*u,{.93f,.13f,.48f},i==chosen?1.f:.5f,i==chosen?.85f:.3f,.52f);   // the logo's pink
            if(i==chosen) for(float edge:{ry,ry+51*u}) pen.box(x+14*u,edge,w-28*u,3*u,1,.95f);
        } else if(i==chosen) sheet(pen,x+14*u,ry,w-28*u,54*u,{.976f,.976f,.98f},1,.5f,.52f);     // white, with dark words
        else if(i+1<rowPhoto && i+1!=chosen) pen.box(x+14*u,ry+54*u,w-28*u,2*u,1,.17f);
        drawIcon(pen,x+30*u,ry+(54-32)/2*u,32*u,i,shade);
        put(pen,x+80*u,ry+9*u,names[i],27*u,VISE_TEXT_ALIGN_LEFT,shade,weight);
        char shown[60];snprintf(shown,sizeof shown,i==chosen?"<  %s  >":"%s",values[i]);
        put(pen,x+w-30*u,ry+9*u,shown,27*u,VISE_TEXT_ALIGN_RIGHT,shade,weight);
    }
    constexpr const char* about[rowCount]={"Keeps the lights you placed, to use them again.","How fast the view turns.","How fast the free camera flies.",
        "Only in Photo Mode. The game's own time comes back after it.","Only in Photo Mode. The game's own weather comes back after it.",
        "","","Saves the photo at the game's own size, or 2 or 4 times that."};
    put(pen,x+30*u,y+h-108*u,about[chosen],25*u,VISE_TEXT_ALIGN_LEFT);
    std::string line;
    {std::lock_guard guard(messageLock);if(messageTime && GetTickCount64()-messageTime<4000) line=message;}
    if((timeWant!=timeIs||weatherWant!=weatherIs||wetWant!=wetIs) && GetTickCount64()-skyAsked>3000) line="THE GAME HAS NOT CHANGED IT YET";
    if(line.starts_with("PHOTO SAVED")) line.clear();                  // the card says so
    if(!line.empty()) return put(pen,x+30*u,y+h-56*u,gentle(line.c_str()).c_str(),24*u,VISE_TEXT_ALIGN_LEFT);
    const char* yes=typing?"ENTER":"A";const char* load=typing?"F":"Y";const char* no=typing?"T":"B";const char* sides=typing?"LEFT RIGHT":"DH";
    std::vector<std::pair<const char*,const char*>> hints;
    if(chosen==rowLights) hints={{load,"Load"},{"X","Save"},{no,"Back"}};
    else if(chosen==rowPhoto) hints={{sides,"Resolution"},{yes,"Render"},{no,"Back"}};
    else hints={{sides,"Change"},{no,"Back"}};
    float hx=x+30*u;
    for(const auto& [with,words]:hints) {
        glyphs.row(hx,y+h-60*u,with);
        hx+=glyphs.length(with)+12*u;
        put(pen,hx,y+h-58*u,words,25*u,VISE_TEXT_ALIGN_LEFT);
        hx+=wide(pen,words,25*u)+38*u;
    }
}

void VISE_CALL drawHud(void*,const vise_draw_api_v1* draw) {
    if(!draw || !photoOpen()) return;
    const Pen pen(draw);
    const int taking=shotStage;
    if(taking==shotTiles) return;                                     // this would be in the picture
    auto notice=[&](const std::string& words) {lineBox(pen,draw->viewport_height*.14f,{words});};
    if(taking==shotCountdown) {
        const int wait=std::max(1,shotCountdownSeconds-int((GetTickCount64()-shotStart)/1000));
        return lineBox(pen,draw->viewport_height*.14f,{"Hide the game's menu with",device==devKeys?"#F":"#Y","Photo in "+std::to_string(wait)});
    }
    drawPanel(pen);
    static bool wasFlying=false;static ULONGLONG flew=0;                // only the overlay's thread comes here
    if(const bool now=freeCamera;now!=wasFlying) {wasFlying=now;flew=now?GetTickCount64():0;}
    if(panelHidden && panelTime.load()>=flew) flew=0;                    // hiding the controls clears the screen
    const auto finished=shotDone.load();
    if(taking==shotSaving) drawCard(pen,false);
    else if(finished && GetTickCount64()-finished<6000) drawCard(pen,true);
    else if(!tabOpen && flew && GetTickCount64()-flew<8000)             // why the game's menu does not answer now
        drawSwitched(pen);
    else if(!tabOpen) {
        std::lock_guard guard(messageLock);
        if(messageTime && GetTickCount64()-messageTime<5000 && message.starts_with("P")) notice(gentle(message.c_str()));
    }
    if(tabOpen) drawTab(pen);
    auto badge=[&](const char* words,float at) {lineBox(pen,draw->viewport_height*at,{gentle(words)});};    // a number that is changing
    if(const auto time=rollTime.load();time && !tabOpen && GetTickCount64()-time<1500) {
        char text[40];snprintf(text,sizeof text,"ROLL  %.0f",rollShown.load()+0.f);
        badge(text,.082f);
    }
    if(const auto time=speedTime.load();time && !tabOpen && GetTickCount64()-time<1500) {
        char text[48];snprintf(text,sizeof text,"FLY SPEED  %g M/S%s",flySteps[flyStep]*(fast?fastTimes:1),fast?"  (FAST)":"");
        badge(text,.139f);
    }
    if(const auto time=fovTime.load();time && GetTickCount64()-time<1500) {
        char text[40];snprintf(text,sizeof text,"FIELD OF VIEW  %.0f",fovShown.load());
        badge(text,.025f);
    }
}

// Time and weather. The world stays as still as Photo Mode wants it: only the clock and the
// kind of weather are set, and both are put back afterwards. No ticks run in Photo Mode, so natives
// do not work there: these are the functions behind SET_CLOCK_TIME and SET_CURR_WEATHER_STATE,
// called with the lock the natives take.
constexpr uint64_t skyBlend=0xAB46150,skyTypes=0xAB46190,skyFrozen=0xAB461D0,skyForced=0xAB461E8,skyWet=0xAB46220,wetForced=0xAB46410,wetPile=0x876F944,wetLimit=0xAB49F88,skyRain=0xAB46200,rainLine=0x876F91C,rainFade=0x876F934,skyClock=0xAB5CDD0;
constexpr uint64_t clockSet=0x3CDE5E0,weatherSet=0x2370DB0,weatherFind=0x1CD5210;
constexpr uint8_t clockBytes[]={0x56,0x57,0x53,0x48,0x83,0xEC,0x20,0x45,0x84,0xC9,0x74,0x13,0x89,0xCE,0x89,0xD7};
constexpr uint8_t skyBytes[]={0x89,0x0D,0x32,0x54,0x7D,0x08,0x89,0x15,0x30,0x54,0x7D,0x08};   // of weatherSet, writes skyForced
struct {
    bool known=false,weather=false;int hours,minutes,seconds;
    uint8_t blend[4],types[12],frozen[1],forced[16],wet[24],force[8],pile[4],rain[12],line[4],fade[8];
    template<class F> void each(F&& f) {f(skyBlend,blend);f(skyTypes,types);f(skyFrozen,frozen);f(skyForced,forced);f(skyRain,rain);}
    template<class F> void eachWet(F&& f) {f(skyWet,wet);f(wetForced,force);f(wetPile,pile);f(rainLine,line);f(rainFade,fade);}
} ownSky;
// The game's own search, other names included. Some names lead to a kind it does not have: no.
int weatherKind(uint32_t hash) {
    const auto count=get<uint32_t>(game+0xAB45E80);
    if(!hash||!count||count>4096||!get<void*>(game+0xAB45EB8)) return -1;
    const int kind=reinterpret_cast<int(GAME_CALL*)(uint32_t)>(game+weatherFind)(hash);
    return kind>=0 && uint32_t(kind)<count?kind:-1;
}
// How cloudy, rainy and snowy a kind of weather is. The game takes these over in the update that stands
// still in Photo Mode (and its rain from moving clouds), so that Rain was only fog there.
struct Rain {float level[3];};
Rain rainOf(int kind,float least) {
    Rain r;memcpy(&r,ownSky.rain,sizeof r);
    if(const auto data=get<const uint8_t*>(get<const uint8_t*>(game+0xAB45EB8)+kind*0x38+0x28)) {
        memcpy(r.level,data+4,4);memcpy(r.level+1,data+24,8);
        for(auto& v:r.level) if(!(v>=0&&v<=1)) v=std::clamp(std::isfinite(v)?v:0.f,0.f,1.f);
    }
    r.level[1]=std::max(r.level[1],least);
    return r;
}
// The weather's own update stands still in Photo Mode, and with it how wet the ground is. This is
// its step for the ground and then the puddles: with both levels forced it only sets them.
constexpr uint64_t wetUpdate=0xD74BF0;
constexpr uint8_t wetBytes[]={0x48,0x81,0xEC,0x88,0x00,0x00,0x00,0xC5,0x78,0x29,0x5C,0x24,0x70};
// The picture also takes three values that only follow real rain over game time, which stands still too:
// the water that has piled up (wetPile, +0.2 a second in rain), how dry the ground is (skyWet+20, falls
// in rain) and the most puddles this weather allows (wetLimit). Held every frame, so any weather does.
struct {float own=0,set=-1;} wetTop;
void ownLimit() {
    if(wetTop.set>=0 && get<float>(game+wetLimit)==wetTop.set) memcpy(game+wetLimit,&wetTop.own,4);
    wetTop.set=-1;
}
void holdWet(float level) {
    memcpy(game+wetPile,&level,4);
    // Wet ground is drawn as wet for as long as it rains at least this much: at 0 it needs no rain.
    float line=0;if(level<=0) memcpy(&line,ownSky.line,4);memcpy(game+rainLine,&line,4);
    // Out in the rain lately, for the world and for where the player is: -1 is never, 1 is two seconds of it.
    // It rises and falls over game time, so in Photo Mode it stayed at -1 and all the rest was not drawn.
    const float lately=level>0?1.f:-1.f,fade[]={lately,lately};memcpy(game+rainFade,fade,sizeof fade);
    float dry;memcpy(&dry,ownSky.wet+20,4);dry=std::min(dry,1-level);memcpy(game+skyWet+20,&dry,4);
    if(const float top=get<float>(game+wetLimit);top<level) {wetTop={top,level};memcpy(game+wetLimit,&level,4);}
}
void setWet(float level) {
    const ScriptLock lock;
    ownLimit();
    const float both[]={level,level};memcpy(game+wetForced,both,sizeof both);
    reinterpret_cast<void(GAME_CALL*)()>(game+wetUpdate)();
    memcpy(game+skyWet+16,&level,4);                                  // forcing puddles leaves out the level the picture uses
}
void ownWet() {
    const ScriptLock lock;
    ownLimit();
    ownSky.eachWet([](uint64_t at,auto& bytes){memcpy(game+at,bytes,sizeof bytes);});
}
// For the log: what the weathering pass of the picture has been given.
void noteWet(const char* when) {
    float buffer[3]={-1,-1,-1};
    if(const auto at=get<const uint8_t*>(game+0x91884F8)) {memcpy(buffer,at+320,8);memcpy(buffer+2,at+452,4);}
    note("PhotoModeExtended: %s: wet %.2f, puddles %.2f of %.2f, water %.2f, dryness %.2f, rain %.2f (line %.3f), clouds %.2f; drawn puddles %.2f (%.2f, of %.2f), pass %d %d, indoors %d %d, still %d, stage %d, fades %.2f %.2f",when,
        get<float>(game+skyWet+8),get<float>(game+skyWet+16),get<float>(game+wetLimit),get<float>(game+wetPile),get<float>(game+skyWet+20),get<float>(game+skyRain+4),get<float>(game+rainLine),get<float>(game+skyRain),
        buffer[0],buffer[1],buffer[2],get<uint8_t>(game+0x876F840),get<uint8_t>(game+0x876F8C8),get<uint8_t>(game+0x876F94D),get<uint8_t>(game+0x876F94E),get<uint8_t>(game+0x876F94C),get<int>(game+0x876F93C),
        get<float>(game+0x876F954),get<float>(game+0x876F958));
    // Everything else that pass reads, to hold against the same lines from real rain.
    auto list=[&](const char* name,uint64_t from,int count) {
        std::string line;
        for(int i=0;i<count;i++) {char t[24];snprintf(t,sizeof t," %.4g",get<float>(game+from+i*4));line+=t;}
        note("PhotoModeExtended:   %s:%s",name,line.c_str());
    };
    list("rained on",rainFade,2);list("levels",skyWet,8);list("wet settings",0x876F8CC,22);
    list("region",0xAB49F80,20);list("region, drawn",0xAB4B640,20);
}
void setClock(int hours,int minutes,int seconds) {
    {const ScriptLock lock;reinterpret_cast<void(GAME_CALL*)(int,int,int,bool)>(game+clockSet)(hours,minutes,seconds,false);}
    note("PhotoModeExtended: time set to %02d:%02d, the clock says %02d:%02d",hours,minutes,get<int>(game+skyClock),get<int>(game+skyClock+4));
}
void skyWork() {
    static ULONGLONG open=0,changed=0,again=0;static int type=-1;static float sky=0;
    const auto time=GetTickCount64();
    if(photoOpen()) open=time;
    else if(!ownSky.known || time-open<1500) return;                   // a long frame is not the end of Photo Mode
    else {
        if(timeIs>=0) setClock(ownSky.hours,ownSky.minutes,ownSky.seconds);
        if(weatherIs) {
            const ScriptLock lock;
            ownSky.each([](uint64_t at,auto& bytes){memcpy(game+at,bytes,sizeof bytes);});
            note("PhotoModeExtended: the game's own weather is back");
        }
        if(wetIs>=0) {ownWet();note("PhotoModeExtended: the ground is as wet as before");}
        wetWant=wetIs=-1;wetKnown=false;
        ownSky.known=false;timeWant=timeIs=ownMinutes=-1;weatherWant=weatherIs=0;changed=0;
        return;
    }
    if(!ownSky.known) {
        const int h=get<int>(game+skyClock),m=get<int>(game+skyClock+4),s=get<int>(game+skyClock+8);
        ownSky.weather=!memcmp(game+weatherSet,skyBytes,sizeof skyBytes);int kinds=0;
        for(int i=1;i<weatherCount;i++) {
            uint32_t found=0;
            if(ownSky.weather) for(auto name:weathers[i].names) if(!found && weatherKind(name)>=0) found=name;
            weatherHash[i]=found;kinds+=found!=0;
        }
        auto keep=[](uint64_t at,auto& bytes){memcpy(bytes,game+at,sizeof bytes);};
        ownSky.each(keep);ownSky.eachWet(keep);
        wetKnown=!memcmp(game+wetUpdate,wetBytes,sizeof wetBytes);
        ownSky.hours=h;ownSky.minutes=m;ownSky.seconds=s;ownSky.known=true;
        if(h>=0&&h<24&&m>=0&&m<60&&s>=0&&s<60&&!memcmp(game+clockSet,clockBytes,sizeof clockBytes)) ownMinutes=h*60+m;
        note("PhotoModeExtended: the game's own time is %02d:%02d, sky drawn for %.2f h, weather %d/%d, %d of %d kinds found%s",h,m,get<float>(game+0x8617FC0)*24,
            get<int>(game+skyTypes),get<int>(game+skyTypes+4),kinds,weatherCount-1,ownMinutes<0?", time not available":"");
        noteWet("the game's own ground");
    }
    if(const int want=timeWant;want!=timeIs) {
        if(want<0) setClock(ownSky.hours,ownSky.minutes,ownSky.seconds); else setClock(want/2,want%2*30,0);
        timeIs=want;changed=time;sky=get<float>(game+0x8617FC0);
    }
    static Rain rain{};
    const int want=weatherWant;
    // Set again if the game's own weather comes through, at most once a second.
    const bool lost=want && want==weatherIs && get<int>(game+skyTypes)!=type && time-again>1000;
    if(want!=weatherIs || lost) {
        if(want) {
            {
                const ScriptLock lock;
                if(const int kind=weatherKind(weatherHash[want]);kind>=0) {
                    reinterpret_cast<void(GAME_CALL*)(int,int,float,bool)>(game+weatherSet)(kind,kind,0,true);
                    rain=rainOf(kind,weathers[want].rain);
                } else rain=rainOf(get<int>(game+skyTypes),0);
            }
            type=get<int>(game+skyTypes);
            if(!lost) note("PhotoModeExtended: weather set to %s (%d), clouds %.2f, rain %.2f, snow %.2f",weathers[want].words,type,rain.level[0],rain.level[1],rain.level[2]);
        } else {
            const ScriptLock lock;
            ownSky.each([](uint64_t at,auto& bytes){memcpy(game+at,bytes,sizeof bytes);});
            note("PhotoModeExtended: the game's own weather is back");
        }
        weatherIs=want;again=time;if(!lost) {changed=time;sky=get<float>(game+0x8617FC0);}
    }
    if(want) memcpy(game+skyRain,&rain,sizeof rain);
    // The ground. Set again if the game's own level comes through, at most once a second.
    static ULONGLONG wetTime=0;static float wetSet=0;
    const int wet=wetWant;const bool dried=wet>=0 && wet==wetIs && get<float>(game+skyWet+16)!=wetSet && time-wetTime>1000;
    if(wet!=wetIs || dried) {
        if(wet>=0) setWet(float(wet)/10); else ownWet();
        wetSet=get<float>(game+skyWet+16);wetIs=wet;wetTime=time;
        if(!dried) {
            changed=time;sky=get<float>(game+0x8617FC0);
            float dry,pile;memcpy(&dry,ownSky.wet+20,4);memcpy(&pile,ownSky.pile,4);
            note("PhotoModeExtended: ground %s: wet %.2f, puddles %.2f (this weather's own %.2f to %.2f; the game's own water %.2f, dryness %.2f)",wet<0?"as in the game":"set",get<float>(game+skyWet+8),wetSet,
                get<float>(game+0xAB49F84),get<float>(game+wetLimit),pile,dry);
        }
    }
    if(wet>=0) holdWet(float(wet)/10);
    // Whether the picture follows while the world stands still: the time the sky is drawn for, and the rain.
    if(changed && time-changed>1500) {
        changed=0;
        note("PhotoModeExtended: 1.5 s later: clock %02d:%02d, sky drawn for %.2f h (was %.2f), weather %d/%d (%.2f)",get<int>(game+skyClock),get<int>(game+skyClock+4),
            get<float>(game+0x8617FC0)*24,sky*24,get<int>(game+skyTypes),get<int>(game+skyTypes+4),get<float>(game+skyTypes+8));
        noteWet("ground");
    }
}
// Runs after every update of a Photo Mode camera, and in ticks the rest of the time.
bool readByRunner() {
#ifdef _WIN32
    if(padSlot.before!=game+padFunction) return true;
#endif
    return memcmp(game+padFunction,padBytes,sizeof padBytes)!=0;
}
void work() {
    std::unique_lock guard(workLock,std::try_to_lock);
    if(!guard) return;
    skyWork();
    static bool logged=false;
    if(!logged && seen.load(std::memory_order_relaxed)) {
        logged=true;
        host->log(host->ctx,VISE_LOG_INFO,view("PhotoModeExtended: stock photo camera active, collision off"));
    }
    static bool padLogged=false;
    if(!padLogged && padSeen.load(std::memory_order_relaxed)) {
        padLogged=true;
        host->log(host->ctx,VISE_LOG_INFO,view(readByRunner()?
            "PhotoModeExtended: controller found, read by the runner":"PhotoModeExtended: controller found"));
    }
    // Only if the game's light update is not running: it does this itself, at a better moment.
    if(GetTickCount64()-lightsApplied>1000) {
        if(lightJob && photoOpen()) note("PhotoModeExtended: the game's light update is not running");
        doLightJob();
        holdLights(lightManager());
    }
    if(!tabOpen && settingsChanged.exchange(false) && !saveSettings()) note("PhotoModeExtended: could not write the settings file");
    // How Photo Mode holds the world still, read only: once per visit, a few seconds in.
    static ULONGLONG since=0;static bool told=false;static uint32_t clock=0;
    if(!photoOpen()) {since=0;told=false;}
    else if(!since) {
        since=GetTickCount64();
        if(const auto at=placeTime.load()) note("PhotoModeExtended: Photo Mode opened, the player's place is %.1f s old",float(since-at)/1000);
        clock=get<uint32_t>(game+0xABBEF40);
    }
    else if(!told && GetTickCount64()-since>3000) {
        told=true;
        note("PhotoModeExtended: pause state: user %d, menu %d (asked %d), mask %d, requests %u/%u, scale %.3g, world moved %u ms in 3 s",
            game[0xABBE2E0],game[0xABBE2E1],game[0x7446279],game[0x7446278],get<uint32_t>(game+0x74462F0),get<uint32_t>(game+0x74462F4),
            get<float>(game+0x6DF5B80),get<uint32_t>(game+0xABBEF40)-clock);
    }
    std::deque<std::string> lines;
    {
        std::lock_guard swapping(noteLock);
        lines.swap(notes);
    }
    for(auto& line:lines) host->log(host->ctx,VISE_LOG_INFO,{line.data(),line.size()});
}
// Asking the game for the player's place can hold up the frame: 20 to 30 ms now and then under
// Tequila's native version, once 0.95 s soon after the start. Only light presets need it. So it is
// asked for when Options is pressed, the way to the pause menu and Photo Mode, and otherwise only
// every ten seconds, in case Photo Mode was opened some other way. Not at all in the first 30 s.
void VISE_CALL tick(void*,double) {
    constexpr ULONGLONG first=30000,every=10000;
    static ULONGLONG started=0,asked=0;static int told=0;
    const auto time=GetTickCount64();
    if(!started) started=asked=time;
    const bool pressed=placeWanted.exchange(false);
    if(pressed || (time-started>first && time-asked>every)) {
        LARGE_INTEGER from,to;QueryPerformanceCounter(&from);
        rememberPlayer();
        QueryPerformanceCounter(&to);
        asked=time;
        const float took=flight.seconds(to.QuadPart-from.QuadPart)*1000;
        if(told<30 && (told<3||took>8)) {
            told++;
            note("PhotoModeExtended: player's place took %.2f ms (%s, %.0f s after the start)",took,pressed?"Options":"by the clock",float(time-started)/1000);
        }
    }
    work();
}

template<class F,size_t N> vise_status_t hook(uint64_t rva,F* detour,F** original,const uint8_t (&bytes)[N],vise_handle_t* id) {
    vise_hook_desc_v1 d{};
    d.size=sizeof d;
    d.target_rva=rva;
    d.detour=reinterpret_cast<void*>(detour);
    d.original=reinterpret_cast<void**>(original);
    d.expected=bytes;
    d.expected_len=N;
    const auto status=host->register_hook(host->ctx,&d,id);
    if(status!=VISE_OK) noteNow("PhotoModeExtended: the game function at %llX could not be used (%d)",static_cast<unsigned long long>(rva),int(status));
    return status;
}
void cleanup() {
    shotCancel=true;stage.end();
#ifndef _WIN32
    for(int i=0;i<300 && shotStage!=shotNone;i++) Sleep(10);           // PengVIn wants a mod's threads gone
#endif
    if(tickHook.id) host->unregister_tick(host->ctx,tickHook);
    if(hudHook.id) host->unregister_hud(host->ctx,hudHook);
    if(writeHook.id) host->unregister_hook(host->ctx,writeHook);
    if(addHook.id) host->unregister_hook(host->ctx,addHook);
    if(lightHook.id) host->unregister_hook(host->ctx,lightHook);
#ifdef _WIN32
    padSlot.remove();
#endif
    if(padHook.id) host->unregister_hook(host->ctx,padHook);
    if(updateHook.id) host->unregister_hook(host->ctx,updateHook);
    if(standingHook.id) host->unregister_hook(host->ctx,standingHook);
    if(framingHook.id) host->unregister_hook(host->ctx,framingHook);
    if(sweepHook.id) host->unregister_hook(host->ctx,sweepHook);
    if(collisionHook.id) host->unregister_hook(host->ctx,collisionHook);
    hudHook=tickHook=writeHook=addHook=lightHook=padHook=updateHook=standingHook=framingHook=sweepHook=collisionHook={};
    flight.stop();
}
constexpr uint8_t collisionBytes[]={0x56,0x57,0x55,0x53,0x48,0x83,0xEC,0x28,0x40,0x8A,0xA9,0xE1,0x12,0x00,0x00,0x48,0x89,0xCE,0x48,0x89,0xD3,0x4C,0x89,0xC7};
constexpr uint8_t sweepBytes[]={0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x81,0xEC,0x58,0x0E,0x00,0x00,0xC5,0xF8,0x29,0xBC,0x24};
constexpr uint8_t updateBytes[]={0x41,0x57,0x41,0x56,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x81,0xEC,0x30,0x01,0x00,0x00,0xC5,0x78,0x29,0xA4,0x24,0x20,0x01};
constexpr uint8_t standingBytes[]={0x56,0x53,0x48,0x81,0xEC,0xB8,0x00,0x00,0x00,0xC5,0x78,0x29,0xB4,0x24,0xA0,0x00,0x00,0x00,0xC5,0x78,0x29,0xAC,0x24,0x90};
constexpr uint8_t lightBytes[]={0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x83,0xEC,0x78,0x8B,0x69,0x24,0x48,0x89,0xCE,0x85,0xED};
constexpr uint8_t addBytes[]={0x41,0x57,0x41,0x56,0x56,0x57,0x53,0x48,0x83,0xEC,0x30,0x8B,0x59,0x24,0x48,0x89,0xCE};
constexpr uint8_t writeBytes[]={0x55,0x56,0x57,0x48,0x83,0xEC,0x40,0x48,0x8D,0x6C,0x24,0x40,0x48,0x83,0xE4,0xE0};
constexpr uint8_t framingBytes[]={0x83,0xB9,0x24,0x04,0x00,0x00,0x00,0x0F,0x84,0xD6,0x00,0x00,0x00,0xC5,0xFA,0x10,0x89,0x98,0x03,0x00,0x00,0xC5,0xFA,0x10};
}

VISE_PLUGIN_ENTRY(const vise_host_api_v1* api,vise_plugin_info_v1* info) {
    if(!api||!info||api->abi_major!=1||api->abi_minor<6||
       api->size<offsetof(vise_host_api_v1,unregister_hook)+sizeof(void*)) return VISE_ERR_ABI_MISMATCH;
    host=api;
    *info={sizeof(*info),1,6,view("mhsndphlvi native photomode"),view(PME_VERSION),view("PhotoModeExtended")};
    if(!host->log||!host->register_tick||!host->unregister_tick||!host->register_hook||!host->unregister_hook||!host->target_image||!host->register_hud||!host->unregister_hud||!host->invoke_native) return VISE_ERR_NOT_SUPPORTED;
    seen=false;
    vise_target_image_info_v1 image{};
    image.size=sizeof image;
    if(const auto st=host->target_image(host->ctx,&image);st!=VISE_OK) return st;
    game=reinterpret_cast<uint8_t*>(image.base_address);
    loadSettings();
#ifdef _WIN32
    {   // Which launcher this is, for reports. Only the file's name, not the folder.
        char path[MAX_PATH]{};GetModuleFileNameA(nullptr,path,MAX_PATH-1);
        const char* name=strrchr(path,'\\');
        noteNow("PhotoModeExtended: runner %s",name?name+1:path);
    }
#endif
    auto status=hook(0x0ABD500,&collisionUpdate,&collisionOriginal,collisionBytes,&collisionHook);
    if(status==VISE_OK) status=hook(0x4B913E0,&photoSweep,static_cast<decltype(&photoSweep)*>(nullptr),sweepBytes,&sweepHook);
    if(status==VISE_OK) status=hook(0x32237E0,&framingRead,&framingOriginal,framingBytes,&framingHook);
    if(status==VISE_OK) status=hook(0x3222D50,&orbitUpdate,&orbitOriginal,updateBytes,&updateHook);
    if(status==VISE_OK) status=hook(0x3220C70,&standingUpdate,&standingOriginal,standingBytes,&standingHook);
    if(status==VISE_OK) status=hook(0x2361430,&lightsApply,&lightsOriginal,lightBytes,&lightHook);
    if(status==VISE_OK) status=hook(0x2361BE0,&lightAdd,&addOriginal,addBytes,&addHook);
    if(status==VISE_OK) status=hook(0x45070E0,&framingWrite,&writeOriginal,writeBytes,&writeHook);
    // After the hooks above: they have checked that this is the right build.
#ifdef _WIN32
    if(status==VISE_OK) status=padSlot.install();
#else
    if(status==VISE_OK) status=hook(padFunction,&padUpdate,&padOriginal,padBytes,&padHook);
#endif
    if(status==VISE_OK) status=host->register_tick(host->ctx,tick,nullptr,&tickHook);
    if(status==VISE_OK) status=host->register_hud(host->ctx,drawHud,nullptr,&hudHook);
    if(status!=VISE_OK) cleanup();
    host->log(host->ctx,status==VISE_OK?VISE_LOG_INFO:VISE_LOG_ERROR,view(
        status==VISE_OK?"PhotoModeExtended " PME_VERSION ": native Photo Mode hooks installed":
        status==VISE_ERR_NOT_FOUND?"PhotoModeExtended " PME_VERSION ": this game build is not supported, nothing changed":
        "PhotoModeExtended " PME_VERSION ": could not install hooks, nothing changed"));
    return status;
}
VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1*) { cleanup(); }
