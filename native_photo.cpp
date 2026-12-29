// Photo Mode Extended, native edition: extends the game's own Photo Mode camera. No menu
// or camera of its own. Built for game build 1.0.2.1 only.
//  - The camera moves through walls and objects.
//  - Options or Share switches between the stock orbit camera and a free camera.
//  - In free camera R2 rises and L2 sinks.
//  - A short button guide, drawn over the game, shows the switch and the L2/R2 meaning.
//  - Options+R1 opens an extra tab, drawn over the game (panel): light presets, look and fly
//    speed. While it is open the stock menu gets no buttons.
//  - Options with D-pad up or down zooms in or out (field of view), left or right tilts (roll).
//  - The extra tab can also save a photo with 2 or 4 times the screen's resolution (takePhoto).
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
#include <string>
#include <thread>
#include <tuple>
#include <vector>

namespace {
const vise_host_api_v1* host;
vise_handle_t collisionHook{},sweepHook{},updateHook{},standingHook{},framingHook{},padHook{},textHook{},lightHook{},addHook{},writeHook{},tickHook{},hudHook{};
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
    template<class Limit> float update(float seen,float move,Limit limit) {
        std::lock_guard guard(lock);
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
enum Row {rowLights,rowLook,rowFly,rowPhoto,rowCount};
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
std::atomic<ULONGLONG> shotStart{};
void startPhoto();
std::atomic<int> rollMove{};                     // the same for roll, 1 is to the right
std::atomic<float> rollShown{};
std::atomic<ULONGLONG> rollTime{};
std::atomic<int> fovMove{};                      // -1, 0 or 1 while the buttons are held
std::atomic<float> fovShown{};
std::atomic<ULONGLONG> fovTime{};

void changeRow(int by) {
    auto step=[&](std::atomic<int>& v,int count){v=std::clamp(v+by,0,count-1);};
    switch(tabRow) {
        case rowLights:presetSlot=(presetSlot+by+presetSlots)%presetSlots;break;
        case rowLook:step(lookStep,int(std::size(lookSteps)));settingsChanged=true;break;
        case rowFly:step(flyStep,int(std::size(flySteps)));settingsChanged=true;break;
        case rowPhoto:shotScale=shotScale==2?4:2;break;
    }
}

// The game merges all controllers into this object once per input frame. It decodes the
// device into padRaw and padSticks, then derives what the rest of the game reads:
// padHeld, padAnalog (one float per button) and the two sticks at padLook.
constexpr size_t padIndex=0x2C, padHeld=0x30, padLook=0x40, padAnalog=0x48, padConnected=0x45C, padSticks=0x498, padRaw=0x4A8;
constexpr uint32_t l1=1u<<2,r1=1u<<3,circle=1u<<5,cross=1u<<6,square=1u<<7,share=1u<<8,options=1u<<11,
    up=1u<<12,right_=1u<<13,down=1u<<14,left=1u<<15,dpad=up|right_|down|left,face=0xF0;
std::atomic<unsigned> toggles{};         // camera switches asked for so far
std::atomic<uint64_t> leftStick[4]{};    // x and y (up positive) as two floats
std::atomic<uint64_t> triggerPair[4]{};  // L2 and R2, 0 to 1, as two floats
std::atomic<bool> padSeen{};

// Turns button changes into actions. Returns the buttons to hide from the game.
struct Buttons {
    std::mutex lock;
    uint32_t pads[4]{},held=0,hidden=0;
    bool combined=false;                 // Options was used with another button
    ULONGLONG lastSwitch=0,repeatAt=0;

    void switchCamera(const char* name) {
        const auto now=GetTickCount64();
        if(now-lastSwitch>150) {
            ++toggles;
            if(auto camera=activeCamera()) note("PhotoModeExtended: %s pressed, Photo Mode camera: %s",name,cameraName(camera));
        }
        lastSwitch=now;
    }
    void steer(uint32_t pressed) {
        if(pressed&up) tabRow=(tabRow+rowCount-1)%rowCount;
        if(pressed&down) tabRow=(tabRow+1)%rowCount;
        if(pressed&left) changeRow(-1);
        if(pressed&right_) changeRow(1);
    }
    // Several pads can carry the same controller, so they count as one.
    uint32_t update(uint32_t index,uint32_t now) {
        std::lock_guard guard(lock);
        pads[index]=now;
        const uint32_t before=held;
        held=pads[0]|pads[1]|pads[2]|pads[3];
        const uint32_t pressed=held&~before,released=before&~held;
        const bool open=photoOpen();
        if(!open) tabOpen=false;
        // The camera must not move while the tiles are taken: every button is ours, Circle stops.
        if(open && shotStage==shotTiles) {
            if(pressed&circle) shotCancel=true;
            hidden=held;
            fovMove=rollMove=0;combined=true;
            return hidden;
        }
        const bool wasOpen=tabOpen;
        const uint32_t block=!open?0:wasOpen?l1|r1|face|dpad:held&options?l1|r1|dpad:0;
        // A hidden press stays hidden until released, so closing the tab with Circle does
        // not also leave Photo Mode.
        hidden=(hidden|(pressed&block)|(wasOpen?held&block:0))&held;

        if(pressed&share) switchCamera("Share");
        if(pressed&options) combined=false;
        if(held&options && open && pressed&(l1|r1|dpad)) combined=true;
        if(released&options && !combined) switchCamera("Options");
        const bool chord=open && held&options;
        rollMove=chord?bool(held&right_)-bool(held&left):0;
        fovMove=chord?bool(held&down)-bool(held&up):0;      // up zooms in
        if(chord) {
            if(pressed&r1) {
                tabOpen=!wasOpen;
                note("PhotoModeExtended: extra tab %s",wasOpen?"closed":"opened");
            }
        } else if(wasOpen) {
            if(pressed&(l1|r1|circle)) {tabOpen=false;note("PhotoModeExtended: extra tab closed");}
            steer(pressed);
            const auto time=GetTickCount64();
            if(pressed&(left|right_)) repeatAt=time+400;
            else if(held&(left|right_) && time>=repeatAt && tabRow!=rowLights) {steer(held&(left|right_));repeatAt=time+110;}
            if(tabRow==rowLights && pressed&cross) lightJob=jobLoad;
            if(tabRow==rowLights && pressed&square) lightJob=jobSave;
            if(tabRow==rowPhoto && pressed&cross && shotStage==shotNone) {tabOpen=false;startPhoto();}
        }
        return hidden;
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
    const uint32_t hide=buttons.update(index,connected?get<uint32_t>(pad+padRaw):0);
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
    const int look=lookSteps[lookStep];
    if(look!=100 && photoOpen()) for(int i=0;i<2;i++) {
        const float v=std::clamp(get<float>(pad+padLook+i*4)*float(look)/100,-1.f,1.f);
        memcpy(pad+padLook+i*4,&v,4);
    }
}
#ifdef _WIN32
// The game only ever calls padUpdate through this entry of the pad's function table. Whatever is
// at padFunction, the game's own code or a runner's, still runs first, no matter which of us
// came first.
struct PadSlot {
    static constexpr uint64_t rva=0x65F1CD0;
    bool on=false;
    static bool swap(void* from,void* to) {
        const auto slot=reinterpret_cast<void**>(game+rva);
        DWORD old=0,unused=0;
        if(!VirtualProtect(slot,sizeof *slot,PAGE_READWRITE,&old)) return false;
        const bool done=InterlockedCompareExchangePointer(slot,to,from)==from;
        VirtualProtect(slot,sizeof *slot,old,&unused);
        return done;
    }
    vise_status_t install() {
        const auto stock=game+padFunction;
        if(get<uint8_t*>(game+rva)!=stock) return VISE_ERR_UNAVAILABLE;
        padOriginal=reinterpret_cast<PadUpdate>(stock);                // before the first call can arrive
        if(!swap(stock,reinterpret_cast<void*>(&padUpdate))) return VISE_ERR_UNAVAILABLE;
        on=true;
        return VISE_OK;
    }
    void remove() {
        if(!on) return;
        if(!swap(reinterpret_cast<void*>(&padUpdate),game+padFunction))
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
    return rise-sink;
}

std::atomic<ULONGLONG> photoTime{};      // last update of any Photo Mode camera
std::atomic<ULONGLONG> guideTime{};      // when the guide was last brought up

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
        const float wanted=zoomSetting.update(usual,moved,[&](float,float to) {return std::clamp(to,std::min(usual,5.f),std::max(usual,130.f));});
        if(moved) {fovShown=wanted;fovTime=GetTickCount64();}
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
            const float wanted=rollSetting.update(seen,stopped?0:float(move)*rollPerSecond*frame,[&](float from,float to) {
                if(from*float(move)<0 && to*float(move)>=0) {stopped=true;return 0.f;}       // level: stays until pressed again
                return to>180?to-360:to<-180?to+360:to;
            });
            if(move) {rollShown=wanted;rollTime=GetTickCount64();}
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

    void stop() {freeCamera=nullptr;heldCamera=nullptr;}
    void before(uint8_t* camera,bool orbit) {
        LARGE_INTEGER time;QueryPerformanceCounter(&time);
        const float gap=seconds(time.QuadPart-last);
        last=time.QuadPart;
        photoTime=GetTickCount64();
        if(gap>.5f) {
            handled=toggles;                                  // presses made outside Photo Mode
            guideTime=photoTime.load();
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
            if(away>.5f) stop();                              // the flown camera is gone
        } else if(orbit?away>.1f && fresh(camera):away>2) {
            stop();                                           // Photo Mode was opened again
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
        if(pressed) guideTime=GetTickCount64();
        if(pressed && freeCamera.load()==camera) {
            stop();
            if(orbit) restoreFraming(camera);
            const Vec d=position+start*-1;
            note("PhotoModeExtended: free camera off, ended %.1f m from where it started",std::sqrt(d.x*d.x+d.y*d.y+d.z*d.z));
            return;
        }
        if(pressed) {
            position=start=readPosition(camera+committed);
            elapsed=0;
            lastFree=last;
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
        const float step=flySteps[flyStep]*std::clamp(elapsed,0.f,.05f);
        auto next=position+get<Vec>(camera+front)*(in.y*step)+get<Vec>(camera+right)*(in.x*step);
        next.z+=readLift()*step;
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
    place={at,heading,true};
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

// Every label on screen is a text object: key at +0x28, resolved once into the text at +0x10.
// The names and keys of Photo Mode's own labels are in no list we have, so log them.
using TextResolve=void(GAME_CALL*)(uint8_t* object,const char* text);
TextResolve textOriginal;
void GAME_CALL textResolve(uint8_t* object,const char* given) {
    textOriginal(object,given);
    const auto text=get<const char*>(object+0x10);
    if(!text||!*text) return;
    const bool open=photoOpen();
    bool found=open;
    for(int i=0;i<64 && text[i] && !found;i++) found=!_strnicmp(text+i,"zoom",4);
    if(!found) return;
    static std::atomic<uint32_t> known[96]{};
    const auto key=get<uint32_t>(object+0x28);
    if(!key) return;
    for(auto& slot:known) {
        uint32_t empty=0;
        if(slot.compare_exchange_strong(empty,key)) {
            note("PhotoModeExtended: label \"%.60s\" key %08X, Photo Mode %s",text,key,open?"open":"closed");
            return;
        }
        if(empty==key) return;
    }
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
    if(!steady(window,photo)) return give("PHOTO FAILED - NO PICTURE FROM THE GAME WINDOW");
    if(!clearestLens(window,scale)) return give("PHOTO FAILED - THE WINDOW CHANGED");
    const auto where=hires::aims(scale);
    std::vector<hires::Image> tiles(where.size());
    for(size_t i=0;i<where.size();i++) {
        stage.look(where[i]);
        if(!steady(window,tiles[i])||tiles[i].w!=photo.w||tiles[i].h!=photo.h) return give("PHOTO FAILED - THE WINDOW CHANGED");
    }
    const float tall=std::tan(stage.fov()*3.14159265f/360),wide=tall*float(client.right)/float(client.bottom);
    stage.end();
    shotStage=shotSaving;
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    const auto from=GetTickCount64();
    float score=0,seenPart=0;
    for(size_t i=0;i<tiles.size();i++) {
        const auto m=hires::settle(tiles[i],photo,where[i],wide,tall,scale);
        score+=m.score*m.share;seenPart+=m.share;
        note("PhotoModeExtended: photo part %d of %d: match %.2f, detail in %.0f%%, used %.0f%%",int(i)+1,int(tiles.size()),m.score,m.share*100,m.used*100);
    }
    // A plain photo is better than a wrong one.
    const bool fits=seenPart<.01f*float(tiles.size())||score/seenPart>.3f;
    auto made=fits?hires::join(tiles,photo,where,wide,tall,scale):std::move(photo);
    const auto path=shot::newFile(fits?scale:1);
    if(path.empty()||!shot::writePng(path,made)) return say("PHOTO FAILED - COULD NOT WRITE THE FILE");
    note("PhotoModeExtended: photo %dx%d, field of view %.1f, match %.2f, put together in %.1f s",made.w,made.h,stage.fov(),seenPart>0?score/seenPart:0.f,float(GetTickCount64()-from)/1000);
    char text[96];
    snprintf(text,sizeof text,fits?"PHOTO SAVED  %d X %d":"PARTS DID NOT LINE UP - SAVED AT %d X %d",made.w,made.h);
    say(text);
}
void startPhoto() {
    shotCancel=false;shotStart=GetTickCount64();shotStage=shotCountdown;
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
    void outlined(float x,float y,const char* words,float px,int align) const {
        const float o=2*unit;
        for(int dx=-1;dx<=1;dx++) for(int dy=-1;dy<=1;dy++) if(dx||dy) text(x+dx*o,y+dy*o,words,px,0,align);
        text(x,y,words,px,1,align);
    }
    // The menu button, as the game draws it next to Cinematic in the camera menu.
    void menu(float x,float y,float size) const {
        plate(x,y,size,size);
        for(int i=-1;i<=1;i++) box(x+size*.26f,y+size*(.5f+i*.17f)-1.5f*unit,size*.48f,3*unit,0,1);
    }
    void plate(float x,float y,float w,float h) const {
        const float o=2*unit;
        box(x-o,y-o,w+2*o,h+2*o,0,1,h/2+o);
        box(x,y,w,h,1,1,h/2);
    }
};

// The guide fades so that it stays out of screenshots, and comes back on every switch.
constexpr float guideSeconds=7;
void drawGuide(Pen pen) {
    const float age=float(GetTickCount64()-guideTime.load())/1000;
    pen.alpha=std::clamp(guideSeconds-age,0.f,1.f);
    if(pen.alpha<=0) return;
    const float unit=pen.unit,size=38*unit,edge=pen.draw->viewport_width-52*unit;
    const bool flying=freeCamera.load()!=nullptr;
    float y=pen.draw->viewport_height*.608f-(flying?5:3)*69*unit;
    auto label=[&](float x,const char* words) {pen.outlined(x,y+size/2-34*unit*.62f,words,34*unit,VISE_TEXT_ALIGN_RIGHT);};
    auto button=[&](float right_edge,const char* words,float w) {
        pen.plate(right_edge-w,y,w,size);
        pen.text(right_edge-w/2,y+size/2-24*unit*.62f,words,24*unit,0,VISE_TEXT_ALIGN_CENTER);
    };
    pen.menu(edge-size,y,size);
    label(edge-size-14*unit,flying?"ORBIT CAMERA":"FREE CAMERA");
    for(const auto& [with,words,w]:{std::tuple{"RB","MORE SETTINGS",54.f},{"UP/DOWN","FIELD OF VIEW",128.f},{"LEFT/RIGHT","ROLL",164.f}}) {
        y+=69*unit;
        button(edge,with,w*unit);
        const float x=edge-w*unit-34*unit;
        pen.outlined(x+17*unit,y+size/2-28*unit*.62f,"+",28*unit,VISE_TEXT_ALIGN_CENTER);
        pen.menu(x-size,y,size);
        label(x-size-14*unit,words);
    }
    if(!flying) return;
    for(const auto& [with,words]:{std::pair{"RT","ASCEND"},{"LT","DESCEND"}}) {
        y+=69*unit;
        button(edge,with,54*unit);
        label(edge-68*unit,words);
    }
}

void drawTab(Pen pen) {
    const float u=pen.unit,w=760*u,x=pen.draw->viewport_width/2-w/2,h=(92+rowCount*62+86)*u,y=pen.draw->viewport_height*.94f-h;
    pen.box(x,y,w,h,.04f,.9f,10*u);
    // Tab strip: L1, sliders icon and name, R1.
    pen.box(x,y,w,74*u,.12f,.95f,10*u);
    for(int side=0;side<2;side++) {
        const float bx=side?x+w-80*u:x+22*u;
        pen.plate(bx,y+19*u,58*u,36*u);
        pen.text(bx+29*u,y+22*u,side?"RB":"LB",22*u,0,VISE_TEXT_ALIGN_CENTER);
    }
    const float ix=x+w/2-116*u;
    for(int i=0;i<3;i++) {
        const float ly=y+(25+i*12)*u;
        pen.box(ix,ly,34*u,3*u,1,1);
        pen.box(ix+(i==1?6:20)*u,ly-3.5f*u,10*u,10*u,1,1,5*u);
    }
    pen.text(ix+50*u,y+20*u,"EXTENDED",30*u,1,VISE_TEXT_ALIGN_LEFT);

    char values[rowCount][48];
    const int slot=presetSlot,count=presetCounts[slot];
    if(count) snprintf(values[rowLights],48,"%d  (%d LIGHT%s)",slot+1,count,count==1?"":"S");
    else snprintf(values[rowLights],48,"%d  (EMPTY)",slot+1);
    snprintf(values[rowLook],48,"%d%%",lookSteps[lookStep]);
    snprintf(values[rowFly],48,"%g M/S",flySteps[flyStep]);
    const int scale=shotScale;
    snprintf(values[rowPhoto],48,"%dX  (%d X %d)",scale,int(pen.draw->viewport_width)*scale,int(pen.draw->viewport_height)*scale);
    constexpr const char* names[rowCount]={"LIGHT PRESET","LOOK SENSITIVITY","FLY SPEED","HIGH-RES PHOTO"};
    const int chosen=tabRow;
    for(int i=0;i<rowCount;i++) {
        const float ry=y+(88+i*62)*u,shade=i==chosen?0.f:1.f;
        if(i==chosen) pen.box(x+14*u,ry,w-28*u,54*u,1,.95f,6*u);
        pen.text(x+34*u,ry+9*u,names[i],28*u,shade,VISE_TEXT_ALIGN_LEFT);
        char shown[60];snprintf(shown,sizeof shown,i==chosen?"<  %s  >":"%s",values[i]);
        pen.text(x+w-34*u,ry+9*u,shown,28*u,shade,VISE_TEXT_ALIGN_RIGHT);
    }
    std::string line;
    {std::lock_guard guard(messageLock);if(messageTime && GetTickCount64()-messageTime<4000) line=message;}
    if(line.empty()) line=chosen==rowLights?"A / CROSS  LOAD      X / SQUARE  SAVE      B / CIRCLE  BACK":
        chosen==rowPhoto?"A / CROSS  TAKE PHOTO      LEFT / RIGHT  SIZE      B / CIRCLE  BACK":
        "LEFT / RIGHT  CHANGE      B / CIRCLE  BACK";
    pen.text(x+w/2,y+h-56*u,line.c_str(),24*u,.8f,VISE_TEXT_ALIGN_CENTER);
}

void VISE_CALL drawHud(void*,const vise_draw_api_v1* draw) {
    if(!draw || !photoOpen()) return;
    const Pen pen(draw);
    const int taking=shotStage;
    if(taking==shotTiles) return;                                     // this would be in the picture
    auto notice=[&](const char* words) {pen.outlined(draw->viewport_width/2,draw->viewport_height*.14f,words,34*pen.unit,VISE_TEXT_ALIGN_CENTER);};
    if(taking==shotCountdown) {
        const int wait=std::max(1,shotCountdownSeconds-int((GetTickCount64()-shotStart)/1000));
        char text[80];snprintf(text,sizeof text,"HIDE THE MENU WITH Y / TRIANGLE  -  PHOTO IN %d",wait);
        return notice(text);
    }
    if(taking==shotSaving) notice("SAVING PHOTO...");
    else if(!tabOpen) {
        std::lock_guard guard(messageLock);
        if(messageTime && GetTickCount64()-messageTime<5000 && message.starts_with("P")) notice(message.c_str());
    }
    if(tabOpen) drawTab(pen);
    else drawGuide(pen);
    if(const auto time=rollTime.load();time && !tabOpen && GetTickCount64()-time<1500) {
        char text[40];snprintf(text,sizeof text,"ROLL  %.0f",rollShown.load()+0.f);
        pen.outlined(draw->viewport_width/2,draw->viewport_height*.095f,text,34*pen.unit,VISE_TEXT_ALIGN_CENTER);
    }
    if(const auto time=fovTime.load();time && GetTickCount64()-time<1500) {
        char text[40];snprintf(text,sizeof text,"FIELD OF VIEW  %.0f",fovShown.load());
        pen.outlined(draw->viewport_width/2,draw->viewport_height*.06f,text,34*pen.unit,VISE_TEXT_ALIGN_CENTER);
    }
}

// Runs after every update of a Photo Mode camera, and in ticks the rest of the time.
void work() {
    std::unique_lock guard(workLock,std::try_to_lock);
    if(!guard) return;
    static bool logged=false;
    if(!logged && seen.load(std::memory_order_relaxed)) {
        logged=true;
        host->log(host->ctx,VISE_LOG_INFO,view("PhotoModeExtended: stock photo camera active, collision off"));
    }
    static bool padLogged=false;
    if(!padLogged && padSeen.load(std::memory_order_relaxed)) {
        padLogged=true;
        host->log(host->ctx,VISE_LOG_INFO,view(memcmp(game+padFunction,padBytes,sizeof padBytes)?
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
    else if(!since) {since=GetTickCount64();clock=get<uint32_t>(game+0xABBEF40);}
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
void VISE_CALL tick(void*,double) {
    rememberPlayer();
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
    return host->register_hook(host->ctx,&d,id);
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
    if(textHook.id) host->unregister_hook(host->ctx,textHook);
#ifdef _WIN32
    padSlot.remove();
#endif
    if(padHook.id) host->unregister_hook(host->ctx,padHook);
    if(updateHook.id) host->unregister_hook(host->ctx,updateHook);
    if(standingHook.id) host->unregister_hook(host->ctx,standingHook);
    if(framingHook.id) host->unregister_hook(host->ctx,framingHook);
    if(sweepHook.id) host->unregister_hook(host->ctx,sweepHook);
    if(collisionHook.id) host->unregister_hook(host->ctx,collisionHook);
    hudHook=tickHook=writeHook=addHook=lightHook=textHook=padHook=updateHook=standingHook=framingHook=sweepHook=collisionHook={};
    flight.stop();
}
constexpr uint8_t collisionBytes[]={0x56,0x57,0x55,0x53,0x48,0x83,0xEC,0x28,0x40,0x8A,0xA9,0xE1,0x12,0x00,0x00,0x48,0x89,0xCE,0x48,0x89,0xD3,0x4C,0x89,0xC7};
constexpr uint8_t sweepBytes[]={0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x81,0xEC,0x58,0x0E,0x00,0x00,0xC5,0xF8,0x29,0xBC,0x24};
constexpr uint8_t updateBytes[]={0x41,0x57,0x41,0x56,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x81,0xEC,0x30,0x01,0x00,0x00,0xC5,0x78,0x29,0xA4,0x24,0x20,0x01};
constexpr uint8_t standingBytes[]={0x56,0x53,0x48,0x81,0xEC,0xB8,0x00,0x00,0x00,0xC5,0x78,0x29,0xB4,0x24,0xA0,0x00,0x00,0x00,0xC5,0x78,0x29,0xAC,0x24,0x90};
constexpr uint8_t textBytes[]={0x41,0x56,0x56,0x57,0x55,0x53,0x48,0x83,0xEC,0x50,0x48,0x89,0xCE,0x48,0x8B,0x49,0x10,0x48,0x89,0xD7};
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
    auto status=hook(0x0ABD500,&collisionUpdate,&collisionOriginal,collisionBytes,&collisionHook);
    if(status==VISE_OK) status=hook(0x4B913E0,&photoSweep,static_cast<decltype(&photoSweep)*>(nullptr),sweepBytes,&sweepHook);
    if(status==VISE_OK) status=hook(0x32237E0,&framingRead,&framingOriginal,framingBytes,&framingHook);
    if(status==VISE_OK) status=hook(0x3222D50,&orbitUpdate,&orbitOriginal,updateBytes,&updateHook);
    if(status==VISE_OK) status=hook(0x3220C70,&standingUpdate,&standingOriginal,standingBytes,&standingHook);
    if(status==VISE_OK) status=hook(0x0C3F3E0,&textResolve,&textOriginal,textBytes,&textHook);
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
