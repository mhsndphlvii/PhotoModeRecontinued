// Maps the real game executable and runs its own photo camera update (never the whole game),
// with and without the plugin's hooks. Usage: native-test.exe <game exe> <plugin asi>
#include "test-scene.h"
#include <filesystem>
#include <vise.h>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#pragma comment(lib,"gdiplus.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"user32.lib")
#include <timeapi.h>
#pragma comment(lib,"winmm.lib")
#define GAME_CALL
#define refused(status) (status)          // PengVIn is only told yes or no
#pragma warning(disable:4127)
#else
#include "linux/test-platform.h"
#endif
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#undef NDEBUG
#include <cassert>
static uint8_t* const base=reinterpret_cast<uint8_t*>(0x140000000);
static uint8_t *camera,*aux;
static bool sweepHits,boomHits;
static float sweepFraction;
static int hooks,ticks;
static vise_tick_fn tickFn;
struct Vec {float x,y,z;};
static void pack(uint8_t* to,Vec v) { // world = local + 32 m tile
    short t[2]={short(std::lround(v.x/32)),short(std::lround(v.y/32))};
    v.x-=t[0]*32.f;v.y-=t[1]*32.f;
    memcpy(to,&v,12);memcpy(to+12,t,4);
}
static Vec unpack(const uint8_t* from) {
    Vec v;short t[2];memcpy(&v,from,12);memcpy(t,from+12,4);
    return {v.x+t[0]*32.f,v.y+t[1]*32.f,v.z};
}
static void jump(uint64_t rva,void* to) {
    const uint8_t code[]={0xFF,0x25,0,0,0,0};
    memcpy(base+rva,code,6);memcpy(base+rva+6,&to,8);
}
// Stand-ins for the physics queries, which need the live game.
static bool GAME_CALL stockSweep(const void*,const void*,const void*,float,float* f) {*f=sweepHits?sweepFraction:1;return sweepHits;}
static void GAME_CALL stockCollision(uint8_t* c,const void*,float* position) {
    if(!boomHits) return;
    pack(reinterpret_cast<uint8_t*>(position),{102,200,30});
    c[0x116C]|=1;
}
static void* GAME_CALL attachParent() {return aux;}
static uint8_t collisionSaved[32],sweepSaved[32];
static int failAt=-1;
// Like VISE: moves whole instructions to a trampoline, then jumps to the detour.
struct Patch {uint64_t rva;int bytes;uint8_t saved[32];uint8_t* trampoline;} patches[]={{0x3222D50,17,{},nullptr},{0x7A4150,6,{},nullptr},{0x3220C70,9,{},nullptr},{0x32237E0,7,{},nullptr},{0xC3F3E0,6,{},nullptr},{0x2361430,6,{},nullptr},{0x2361BE0,6,{},nullptr},{0x45070E0,7,{},nullptr}};
static void* follow(Patch& p,void* detour) {
    if(!p.trampoline) p.trampoline=static_cast<uint8_t*>(VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
    memcpy(p.saved,base+p.rva,32);
    memcpy(p.trampoline,p.saved,p.bytes);
    jump(uint64_t(p.trampoline+p.bytes-base),base+p.rva+p.bytes);
    // Five-byte jump at the target, absolute jump in unused memory nearby.
    auto stub=base+0xB1FF000+(&p-patches)*16;
    jump(uint64_t(stub-base),detour);
    base[p.rva]=0xE9;const int rel=int(stub-(base+p.rva+5));memcpy(base+p.rva+1,&rel,4);
    return p.trampoline;
}
static vise_status_t VISE_CALL addHook(void*,const vise_hook_desc_v1* d,vise_handle_t* id) {
    assert(d->size==sizeof *d && !d->flags && !d->reserved && d->expected_len<=32);
    if(hooks==failAt) return VISE_ERR_UNAVAILABLE;
    for(auto& p:patches) if(d->target_rva==p.rva) {
        if(memcmp(base+p.rva,d->expected,d->expected_len)) return VISE_ERR_NOT_FOUND;
        *d->original=follow(p,d->detour);
        *id={uint32_t(10+(&p-patches)),1};++hooks;return VISE_OK;
    }
    const bool sweep=d->target_rva==0x4B913E0;
    assert(sweep||d->target_rva==0xABD500);
    if(memcmp(sweep?sweepSaved:collisionSaved,d->expected,d->expected_len)) return VISE_ERR_NOT_FOUND;
    if(d->original) *d->original=reinterpret_cast<void*>(sweep?(void*)stockSweep:(void*)stockCollision);
    jump(d->target_rva,d->detour);
    *id={sweep?2u:1u,1};++hooks;return VISE_OK;
}
static vise_status_t VISE_CALL dropHook(void*,vise_handle_t id) {
    if(id.id>=10) {auto& p=patches[id.id-10];memcpy(base+p.rva,p.saved,32);--hooks;return VISE_OK;}
    if(id.id==2) jump(0x4B913E0,(void*)stockSweep); else jump(0xABD500,(void*)stockCollision);
    --hooks;return VISE_OK;
}
// A pretend controller behind the game's own pad update: GameInput buttons and sticks.
struct Raw {uint32_t buttons;float lt,rt,lx,ly,rx,ry;} raw{};
static bool plugged=true;
static uint8_t *pad;
static bool GAME_CALL readRaw(void*,Raw* out) {*out=raw;return true;}
static uint32_t GAME_CALL release(void*) {return 0;}
static void* readingTable[32];static void* reading[1]={readingTable};
static void* GAME_CALL deviceSet() {return plugged?aux+0x400:nullptr;}
static void GAME_CALL listDevices(uint32_t,void*,uint8_t* list) {   // count at +4, entries at +8
    const uint32_t one=1;memcpy(list+4,&one,4);
    memset(*reinterpret_cast<uint8_t**>(list+8),0,0x48);
}
static bool GAME_CALL isPad(void*) {return true;}
static void GAME_CALL currentReading(void*,void** out) {*out=reading;}
static uint8_t *secondPad; // the game can feed one controller to several pads
#ifdef _WIN32
// The game calls the pad update only through the pad's function table.
constexpr uint64_t padSlot=0x65F1CD0;
constexpr int hookCount=9;
static void* padEntry() {void* f;memcpy(&f,base+padSlot,8);return f;}
static void padFrame() {for(auto p:{pad,secondPad}) reinterpret_cast<void(GAME_CALL*)(uint8_t*)>(padEntry())(p);}
// A runner that puts its own function in place of the pad update, as the native version of Tequila
// does. It gives up on all input when the first bytes are not the game's.
static uint8_t padStock[32];static int runnerCalls;
static void GAME_CALL runnerPad(uint8_t* p) {++runnerCalls;reinterpret_cast<void(GAME_CALL*)(uint8_t*)>(patches[1].trampoline)(p);}
static void runnerInput() {
    assert(patches[1].rva==0x7A4150 && !memcmp(base+0x7A4150,padStock,32));
    follow(patches[1],reinterpret_cast<void*>(&runnerPad));
}
#else
constexpr int hookCount=10;
static void padFrame() {for(auto p:{pad,secondPad}) reinterpret_cast<void(GAME_CALL*)(uint8_t*)>(base+0x7A4150)(p);}
#endif
static float pan=.3f,distance=6;
static Vec lookNow{-1,0,0};
static bool freshCamera=false;
// When on, the camera obeys the zoom and roll numbers of the framing, as the live game's does.
static bool obeys=false;
static float fovAt0=20,fovAt1=80,rollAt0=-45,rollAt1=45;
static uint8_t *director;
// The camera Photo Mode uses in first person: turns in place, keeps its own position.
static uint8_t* standing;
static Vec standingFrame() {
    memcpy(base+0x98C14C8,&director,8);memcpy(director+0x2D0,&standing,8);
    assert(reinterpret_cast<bool(GAME_CALL*)(uint8_t*)>(base+0x3220C70)(standing));
    return unpack(standing+0x50);
}
static Vec frame(uint64_t vtable,bool photo=true) {
    memset(camera,0,0x8000);
    auto ptr=[](uint8_t* at,void* p){memcpy(at,&p,8);};
    auto num=[](uint8_t* at,std::initializer_list<float> v){memcpy(at,v.begin(),v.size()*4);};
    ptr(camera,base+vtable);
    ptr(camera+0x308,aux);aux[0]=1;
    ptr(camera+0x3CD8,camera+0x5C10);num(camera+0x5C10+0x10F4,{2});
    ptr(camera+0x5EC0,aux+0x100);num(aux+0x100,{.25f});
    ptr(camera+0x6F00,aux+0x200);
    num(camera+0x2F40,{lookNow.x,lookNow.y,lookNow.z});num(camera+0x4310,{lookNow.x,lookNow.y,lookNow.z});
    // Up, square to the look direction, with the rounding noise real frames have.
    static int n;const float flat=std::sqrt(lookNow.x*lookNow.x+lookNow.y*lookNow.y),noise=(++n&1)?1e-4f:-1e-4f;
    num(camera+0x5980,{-lookNow.x/flat*(lookNow.z+noise),-lookNow.y/flat*(lookNow.z+noise),flat});num(camera+0x4970,{50});
    pack(camera+0x35B0,{100,200,30});            // boom pivot
    pack(camera+0x6F50,{100,200,30});            // last committed position
    pack(camera+0x3B50,{110,200,30});            // where the player steered the camera
    alignas(16) float position[4];
    memcpy(position,camera+0x3B50,16);
    reinterpret_cast<void(GAME_CALL*)(uint8_t*,const void*,float*)>(base+0xABD500)(camera+0x5C10,nullptr,position);
    if(freshCamera) memcpy(camera+0x6F50,base+0x98C13B0,16);
    // The director hands its framing to the camera each frame, through the game's own getter.
    ptr(base+0x98C14C8,director);ptr(director+0x2D0,camera);
    alignas(32) float framing[8];
    reinterpret_cast<bool(GAME_CALL*)(uint8_t*,float*)>(base+0x32237E0)(director,framing);
    memcpy(camera+0x6F28,framing,32);
    if(obeys) {
        num(camera+0x4970,{fovAt0+(fovAt1-fovAt0)*framing[4]});
        const float a=(rollAt0+(rollAt1-rollAt0)*framing[5])*.01745329f,c=std::cos(a),s=std::sin(a);
        const Vec up{-lookNow.x/flat*lookNow.z,-lookNow.y/flat*lookNow.z,flat},side{lookNow.y/flat,-lookNow.x/flat,0};
        num(camera+0x5980,{up.x*c+side.x*s,up.y*c+side.y*s,up.z*c});
    }
    if(!photo) return unpack(reinterpret_cast<uint8_t*>(position));
    reinterpret_cast<void(GAME_CALL*)(uint8_t*)>(base+0x3222D50)(camera);
    return unpack(camera+0x50);
}
// Collects what the guide draws.
static vise_hud_fn hudFn;
static int huds;
static std::string drawn;
static float drawnAlpha;
static void guideFrame() {
    drawn.clear();drawnAlpha=0;
    vise_draw_api_v1 d{};d.size=sizeof d;d.viewport_width=2560;d.viewport_height=1440;
    d.draw_rect=[](void*,float x,float y,float w,float h,float,float,float,float a,float){assert(x>0&&y>0&&x+w<2560&&y+h<1440&&a>0);};
    d.draw_text_px=[](void*,float x,float y,vise_str_view_t t,float,int32_t,float r,float,float,float a,int32_t align){
        assert(x>0&&x<2560&&y>0&&y<1400);
        (void)r;(void)align;const auto s=std::string(t.data,t.len)+"|";if(!drawn.ends_with(s)) drawn+=s;  // outline copies count once
        drawnAlpha=a;
    };
    hudFn(nullptr,&d);
}
// The game's own light update runs for real; only the last step, one light, is ours.
static std::string applied;                                       // the lights it was given, in order
static void GAME_CALL applyLight(uint8_t* light,const void*,uint32_t index) {
    float v[4];memcpy(v,light+0x10,12);memcpy(v+3,light+0x48,4);
    char t[80];snprintf(t,80,"%u:%.0f,%.0f,%.0f b%.0f v%d|",index,v[0]+0.f,v[1]+0.f,v[2]+0.f,v[3],light[0x40]);applied+=t;
}
static void lightFrame() {applied.clear();reinterpret_cast<void(GAME_CALL*)()>(base+0x2361420)();}
static float heading=0;static Vec player{100,200,30};
static vise_status_t VISE_CALL native(void*,uint64_t hash,vise_native_ctx_v1* c) {
    memset(c->returns,0,sizeof c->returns);
    if(hash==0x6471F11FF69D8A77) {assert(!c->arg_count);c->returns[0]=7;c->returns[1]=8;}
    else {
        assert(c->args[0]==7&&c->args[1]==8);
        if(hash==0x6C660BB25792A0F9) {assert(c->arg_count==3);memcpy(c->returns,&player,12);}
        else {assert(hash==0x91D0AAF83DCF226A&&c->arg_count==2);memcpy(c->returns,&heading,4);}
    }
    return VISE_OK;
}
static void GAME_CALL clockNow(LARGE_INTEGER* t) {QueryPerformanceCounter(t);}
static int locked;
static void GAME_CALL lockScript(void*) {++locked;}
static void GAME_CALL unlockScript(void*) {--locked;}
std::string logged;                                               // everything the plugin wrote to vise.log
#ifndef _WIN32
#include "linux/test-host.h"
#endif
int main(int argc,char** argv) {
    setvbuf(stdout,nullptr,_IONBF,0);
#ifdef _WIN32
    // Last argument: when the runner takes over the pad update, before the plugin or after it.
    const bool runnerFirst=!strcmp(argv[argc-1],"runner-first"),runnerLast=!strcmp(argv[argc-1],"runner-last");
    if(runnerFirst||runnerLast) --argc;
#endif
    assert(argc==3||argc==4);
#ifdef _WIN32
    AddVectoredExceptionHandler(0,[](EXCEPTION_POINTERS* e)->LONG {
        if(e->ExceptionRecord->ExceptionCode!=EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
        const auto at=e->ExceptionRecord->ExceptionAddress;HMODULE module{};char name[260]{};
        GetModuleHandleExA(6,static_cast<const char*>(at),&module);GetModuleFileNameA(module,name,260);
        printf("crash %08lX at %s+%llX, thread %lu\n",e->ExceptionRecord->ExceptionCode,name,static_cast<unsigned long long>(static_cast<uint8_t*>(at)-reinterpret_cast<uint8_t*>(module)),GetCurrentThreadId());
        const auto sp=reinterpret_cast<uint64_t*>(e->ContextRecord->Rsp);
        for(int i=0;i<400;i++) {HMODULE m{};if(GetModuleHandleExA(6,reinterpret_cast<const char*>(sp[i]),&m)&&m) {GetModuleFileNameA(m,name,260);const char* s=strrchr(name,'\\');printf("  %s+%llX\n",s?s+1:name,static_cast<unsigned long long>(sp[i]-reinterpret_cast<uint64_t>(m)));if(i>150) break;}}
        fflush(stdout);_exit(9);});
    timeBeginPeriod(1);                          // a Sleep(10) of 10 ms, not of whatever the PC's timer does
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
#endif
    const auto photos=std::filesystem::absolute(L"native-build/test-photos");
    // Parts that do not depend on each other run as processes of their own, each with its own plugin copy.
    const bool photoHalf=argc>3&&!strncmp(argv[3],"photo",5),only2=photoHalf&&argv[3][5]=='2',only4=photoHalf&&argv[3][5]=='4',stepPart=argc>3&&!strcmp(argv[3],"menu"),mainPart=argc==3;
    if(photoHalf) std::filesystem::remove_all(photos);
#ifdef _WIN32
    SetEnvironmentVariableW(L"PHOTO_MODE_EXTENDED_FOLDER",photos.c_str());
#else
    setenv("PHOTO_MODE_EXTENDED_FOLDER",photos.c_str(),1);fakeThread();
#endif
    assert(VirtualAlloc(base,0xB200000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE)==base);
    std::ifstream f(argv[1],std::ios::binary);assert(f);
    char head[4096];f.read(head,sizeof head);
    auto nt=reinterpret_cast<IMAGE_NT_HEADERS64*>(head+reinterpret_cast<IMAGE_DOS_HEADER*>(head)->e_lfanew);
    assert(nt->FileHeader.TimeDateStamp==1794606036);
    auto s=IMAGE_FIRST_SECTION(nt);
    for(int i=0;i<2;i++) {                        // .text and .rdata
        f.seekg(s[i].PointerToRawData);
        f.read(reinterpret_cast<char*>(base+s[i].VirtualAddress),s[i].SizeOfRawData);
    }
    assert(f);
    memcpy(base+0x98C13B0,base+0x6164AA0,16);     // the game's "no position" value
    camera=static_cast<uint8_t*>(_aligned_malloc(0x8000,32));aux=static_cast<uint8_t*>(_aligned_malloc(0x1000,32));
    memset(aux,0,0x1000);
    director=static_cast<uint8_t*>(_aligned_malloc(0x1000,32));memset(director,0,0x1000);
    const float start[]={pan,.1f,50,distance};memcpy(director+0x390,start,16);
    director[0x435]=8;
    memcpy(collisionSaved,base+0xABD500,32);memcpy(sweepSaved,base+0x4B913E0,32);
    for(uint64_t r:{0xE4E3D0,0x306E20,0x8F4070,0x8F41B0,0x51245B0,0x53E9F50,0x5720C90,0x0FBCF70,0x4B917B0,0x5772B50}) base[r]=0xC3;
    readingTable[2]=(void*)release;readingTable[22]=(void*)readRaw;
    pad=static_cast<uint8_t*>(_aligned_malloc(0x1000,32));memset(pad,0,0x1000);
    static void* padTable[32];padTable[14]=(void*)release;void* t=padTable;memcpy(pad,&t,8); // slot 14: clear, on unplug
    secondPad=static_cast<uint8_t*>(_aligned_malloc(0x1000,32));memcpy(secondPad,pad,0x1000);secondPad[0x2C]=1;
    jump(0x299030,(void*)deviceSet);jump(0x2990A0,(void*)listDevices);
    jump(0x6AEC10,(void*)isPad);jump(0x2211B40,(void*)currentReading);
    jump(0x53B61C0,(void*)attachParent);jump(0x4B40,(void*)lockScript);jump(0x4D9DAB0,(void*)unlockScript);
    jump(0xABD500,(void*)stockCollision);jump(0x4B913E0,(void*)stockSweep);

    constexpr uint64_t orbit=0x63D96D0,other=0x63D95C0;
    struct Case {const char* name;bool sweep,boom;} cases[]={{"open space",0,0},{"sweep hits",1,0},{"boom hits",0,1},{"both hit",1,1}};
    sweepFraction=.4f;
    auto run=[&](bool installed) {
        for(auto& c:cases) {
            sweepHits=c.sweep;boomHits=c.boom;
            Vec p=frame(orbit);
            printf("  %-11s x=%.3f blocked=%d\n",c.name,p.x,camera[0x6F70]);
            const bool free=std::fabs(p.x-110)<.01f && !camera[0x6F70];
            assert(free==(installed||(!c.sweep&&!c.boom)));
            assert(std::fabs(p.y-200)<.01f && std::fabs(p.z-30)<.01f);
        }
    };
    puts("stock (steered from x=100 to x=110):");run(false);

    vise_host_api_v1 h{};h.size=sizeof h;h.abi_major=1;h.abi_minor=6;
    h.log=[](void*,vise_log_level_t,vise_str_view_t t){logged.append(t.data,t.len)+="\n";printf("  log: %.*s\n",int(t.len),t.data);};
    h.register_tick=[](void*,vise_tick_fn fn,void*,vise_handle_t* id){tickFn=fn;*id={3,1};++ticks;return vise_status_t(VISE_OK);};
    h.unregister_tick=[](void*,vise_handle_t){--ticks;return vise_status_t(VISE_OK);};
    h.target_image=[](void*,vise_target_image_info_v1* i){i->base_address=uint64_t(base);return vise_status_t(VISE_OK);};
    h.register_hud=[](void*,vise_hud_fn fn,void*,vise_handle_t* id){hudFn=fn;*id={4,1};++huds;return vise_status_t(VISE_OK);};
    h.unregister_hud=[](void*,vise_handle_t){--huds;return vise_status_t(VISE_OK);};
    h.invoke_native=native;
    h.register_hook=addHook;h.unregister_hook=dropHook;
#ifdef _WIN32
    auto m=LoadLibraryA(argv[2]);assert(m);
    auto init=reinterpret_cast<vise_plugin_entry_fn>(GetProcAddress(m,"vise_plugin_init"));
    auto stop=reinterpret_cast<vise_plugin_shutdown_fn>(GetProcAddress(m,"vise_plugin_shutdown"));
    assert(init&&stop);
#else
    loadMod(argv[2]);
    const auto init=startMod;const auto stop=stopMod;                 // through the PengVIn interface
#endif
    vise_plugin_info_v1 info{};
    puts("plugin:");
#ifdef _WIN32
    memcpy(padStock,base+0x7A4150,32);assert(padEntry()==base+0x7A4150);
    if(runnerFirst) runnerInput();
#endif
    assert(init(&h,&info)==VISE_OK && hooks==hookCount && ticks==1);
#ifdef _WIN32
    assert(padEntry()!=base+0x7A4150);
    if(runnerLast) runnerInput();                                     // finds the game's own bytes
    if(!runnerFirst&&!runnerLast) assert(!memcmp(base+0x7A4150,padStock,32));
#endif
    run(true);
    tickFn(nullptr,0);
    puts("free camera:");
    sweepHits=boomHits=false;
    constexpr int options=1,share=2,r3=0x2000,up=0x40; // GameInput button bits
    auto set=[&](int b,float x,float y){raw={uint32_t(b),0,0,x,y,.5f,-.5f};padFrame();};
    auto director4=[&]{float v[4];memcpy(v,director+0x390,16);return std::vector<float>(v,v+4);};
    auto near2=[](float a,float b){return std::fabs(a-b)<.02f;};
    auto fly=[&](float x,float y,int frames){Vec p{};set(0,x,y);for(int i=0;i<frames;i++){Sleep(10);p=frame(orbit);}set(0,0,0);return p;};
    auto click=[&](int b=2){Sleep(160);set(b,0,0);frame(orbit);set(0,0,0);frame(orbit);return frame(orbit);};
    Vec p=fly(0,1,10);assert(near2(p.x,110));                  // orbit mode ignores our stick
    for(int b:{r3,up}) {set(b,0,0);frame(orbit);p=fly(0,1,10);assert(near2(p.x,110));} // these belong to the game
    p=click();assert(near2(p.x,110)&&near2(p.y,200)&&near2(p.z,30));  // no jump on entry
    p=fly(0,1,30);                                             // looking at -x: forward is -x
    printf("  forward      x=%.2f y=%.2f z=%.2f\n",p.x,p.y,p.z);
    assert(p.x<109.3f&&p.x>108&&near2(p.y,200)&&near2(p.z,30));
    Vec q=fly(1,0,30);                                          // right of -x is +y
    printf("  right        x=%.2f y=%.2f z=%.2f\n",q.x,q.y,q.z);
    assert(near2(q.x,p.x)&&q.y>200.7f&&q.y<202);
    lookNow={0,.6f,.8f};Vec r=fly(0,1,30);                     // look up and north: climb
    printf("  forward+up   x=%.2f y=%.2f z=%.2f\n",r.x,r.y,r.z);
    assert(near2(r.x,q.x)&&r.y>q.y+.4f&&r.z>30.5f&&near2((r.y-q.y)/(r.z-30),.75f));
    Vec idle=frame(orbit);assert(near2(idle.x,r.x)&&near2(idle.z,r.z));  // stays put
    sweepHits=boomHits=true;idle=frame(orbit);assert(near2(idle.z,r.z));sweepHits=boomHits=false;
    // L2 and R2: straight down and up, whatever the camera looks at.
    auto lift=[&](float l,float t){raw={0,l,t,0,0,.5f,-.5f};padFrame();Vec v{};for(int i=0;i<30;i++){Sleep(10);v=frame(orbit);}set(0,0,0);return v;};
    q=lift(0,1);printf("  R2           x=%.2f y=%.2f z=%.2f\n",q.x,q.y,q.z);
    assert(near2(q.x,r.x)&&near2(q.y,r.y)&&q.z>r.z+.7f&&q.z<r.z+2);
    idle=lift(1,0);printf("  L2           x=%.2f y=%.2f z=%.2f\n",idle.x,idle.y,idle.z);
    assert(near2(idle.x,r.x)&&near2(idle.y,r.y)&&idle.z<q.z-.7f);
    r=lift(1,1);assert(near2(r.z,idle.z));r=lift(0,0);assert(near2(r.z,idle.z));
    guideFrame();printf("  guide        %s\n",drawn.c_str());assert(drawn.starts_with("ORBIT CAMERA|")&&drawn.ends_with("RT|ASCEND|LT|DESCEND|"));
    // The stick also pans the stock framing. It must not reach the camera, and must be undone.
    float moved[]={.9f,.8f,70,2};memcpy(director+0x390,moved,16);frame(orbit);
    float used[4];memcpy(used,camera+0x6F08,16);
    assert(used[0]==pan&&used[1]==.1f&&used[2]==70&&used[3]==distance);
    lookNow={-1,0,0};
    p=click(options);printf("  back to orbit x=%.2f y=%.2f z=%.2f\n",p.x,p.y,p.z);
    assert(near2(p.x,110)&&near2(p.y,200)&&near2(p.z,30));
    auto d=director4();assert(d[0]==pan&&d[1]==.1f&&d[2]==70&&d[3]==distance);  // zoom kept
    p=lift(0,1);assert(near2(p.z,30));                              // R2 is the game's again
    guideFrame();assert(drawn.starts_with("FREE CAMERA|")&&drawn.find("ASCEND")==std::string::npos&&drawnAlpha==1);
    for(int i=0;i<34;i++) {Sleep(200);frame(orbit);}               // it fades by itself
    guideFrame();assert(drawnAlpha<1);
    for(int i=0;i<3;i++) {Sleep(200);frame(orbit);}
    guideFrame();assert(drawn.empty());
    click();guideFrame();assert(drawnAlpha==1);                     // a switch brings it back
    Sleep(500);guideFrame();assert(drawn.empty());                  // nothing outside Photo Mode
    frame(orbit);click();
    // Labels go through the game's own resolver; an already resolved one is left alone.
    for(const char* words:{"Zoom","Exit","Zoom"}) {
        alignas(16) uint8_t label[0x40]{};memcpy(label+0x10,&words,8);label[0x28]=0x5A;
        reinterpret_cast<void(GAME_CALL*)(uint8_t*,const char*)>(base+0xC3F3E0)(label,nullptr);
        assert(!memcmp(label+0x10,&words,8));
    }
    tickFn(nullptr,0);
    // Closing and reopening Photo Mode starts in orbit, even at the same address.
    click();fly(0,1,10);Sleep(160);freshCamera=true;p=frame(orbit);freshCamera=false;
    assert(near2(p.x,110));p=fly(0,1,10);assert(near2(p.x,110));
    // Presses made while Photo Mode is closed do not count, nor does an unplugged controller.
    set(share,0,0);set(0,0,0);Sleep(600);frame(orbit);p=fly(0,1,10);assert(near2(p.x,110));
    click();plugged=false;p=fly(0,1,10);assert(near2(p.x,110));plugged=true;click();
    // A hitch does not end free camera.
    click();r=fly(0,1,10);Sleep(300);idle=frame(orbit);assert(near2(idle.x,r.x)&&r.x<109.9f);
    click();
    if(mainPart) puts("extra tab:");
    if(mainPart) {
        constexpr int a=4,b=8,x=0x10,dUp=0x40,dDown=0x80,dLeft=0x100,dRight=0x200,rb=0x800;
        auto held=[&]{uint32_t v;memcpy(&v,pad+0x30,4);uint32_t w;memcpy(&w,secondPad+0x30,4);assert(v==w);return v;};
        auto analog=[&](int i){float v;memcpy(&v,pad+0x48+i*4,4);return v;};
        auto tap=[&](int k){set(k,0,0);frame(orbit);const uint32_t seen=held();set(0,0,0);frame(orbit);return seen;};
        auto number=[&](size_t at){float v;memcpy(&v,camera+at,4);return v;};
        auto has=[&](const char* s){guideFrame();return drawn.find(s)!=std::string::npos;};
        frame(orbit);
        assert(tap(b)==1u<<5 && tap(dDown)==1u<<14 && tap(rb)==1u<<3);   // closed: all the game's
        for(int i=0;i<3;i++) set(0,0,0);
        // Options + D-pad: field of view, no camera switch, and the D-pad is hidden.
        const float lens=number(0x70);assert(lens>40&&lens<60);
        set(options|dDown,0,0);assert(held()==1u<<11 && analog(14)==0);
        for(int i=0;i<30;i++) {Sleep(10);frame(orbit);}
        set(0,0,0);frame(orbit);const float wide=number(0x70);printf("  field of view %.1f -> %.1f\n",lens,wide);
        assert(wide>lens+5&&wide<lens+20);frame(orbit);assert(near2(number(0x70),wide));
        assert(has("FIELD OF VIEW")&&has("FREE CAMERA"));
        set(options|dUp,0,0);for(int i=0;i<300;i++) {Sleep(10);frame(orbit);}set(0,0,0);frame(orbit);
        assert(near2(number(0x70),5));
        p=fly(0,1,10);assert(near2(p.x,110));                       // still orbit
        // R1 is the game's again, alone and together with others.
        constexpr uint32_t R1=1u<<3;
        auto padStep=[&](int k){set(k,0,0);frame(orbit);return held();};
        assert(padStep(rb)==R1&&padStep(rb|a)==(R1|1u<<6)&&padStep(rb|dRight)==(R1|1u<<13)&&!padStep(0));
        assert(!has("FOCUS")&&!has("ROLL  "));
        // Options + D-pad left or right: roll around the viewing direction.
        {
            auto vec=[&](size_t at){hires::V3 v;memcpy(&v,camera+at,12);return v;};
            const auto side=vec(0x20),ahead=vec(0x30),top=vec(0x40);
            auto angle=[&]{return std::atan2(-hires::dot(vec(0x20),top),hires::dot(vec(0x20),side))*57.29578f;};
            auto hold=[&](int k,int frames){set(options|k,0,0);assert(held()==1u<<11&&analog(13)==0&&analog(15)==0);for(int i=0;i<frames;i++) {Sleep(10);frame(orbit);}set(0,0,0);frame(orbit);};
            hold(dRight,60);const float tilt=angle();printf("  roll right %.1f\n",tilt);
            assert(tilt>12&&tilt<35&&vec(0x20).z<side.z&&has("ROLL  "));        // the right side goes down
            const auto front=vec(0x30);assert(hires::dot(front,ahead)>.9999f&&std::fabs(hires::dot(vec(0x20),vec(0x40)))<1e-4f);
            frame(orbit);frame(orbit);assert(near2(angle(),tilt));             // does not add up by itself
            hold(dLeft,200);assert(std::fabs(angle())<.01f&&has("ROLL  0"));      // stops at level
            hold(dLeft,60);assert(angle()<-12);
            p=fly(0,1,5);assert(near2(p.x,110));                             // still orbit
            Sleep(160);freshCamera=true;frame(orbit);freshCamera=false;frame(orbit);assert(std::fabs(angle())<.01f);
            set(options|dUp,0,0);for(int i=0;i<300;i++) {Sleep(10);frame(orbit);}set(0,0,0);frame(orbit);
        }
        assert(tap(dRight)==1u<<13&&tap(a)==1u<<6);                  // alone they are the game's
        // Opening hides the buttons; the one that closes it stays hidden until released.
        set(options,0,0);set(options|rb,0,0);assert(held()==1u<<11);set(rb,0,0);assert(!held());set(0,0,0);frame(orbit);
        assert(has("EXTENDED|")&&has("(EMPTY)")&&!has("FREE CAMERA"));
        assert(!tap(dDown)&&!tap(dRight));                          // look sensitivity 125%
        assert(has("125%"));
        raw={0,0,0,0,0,.6f,0};padFrame();float look;memcpy(&look,pad+0x40,4);
        assert(!tap(dLeft)&&!tap(dLeft));raw={0,0,0,0,0,.6f,0};padFrame();float slow;memcpy(&slow,pad+0x40,4);
        printf("  look stick 125%% %.3f, 90%% %.3f\n",look,slow);assert(std::fabs(slow/look-.9f/1.25f)<.01f);
        assert(!has("TIME")&&!has("SHUTTER"));
        // The game's own frame timer: Photo Mode's pause must be left exactly as it is.
        void* clock=(void*)clockNow;memcpy(base+0x6793550,&clock,8);
        const float one=1,tiny=1e-7f;for(int i=0;i<7;i++) memcpy(base+0x6DD88F0+i*4,&one,4);
        memcpy(base+0x9E4F5C0,&tiny,4);base[0x48EB80]=0xC3;
        
        auto world=[&]{uint32_t u,v;memcpy(&u,base+0xABBEF40,4);for(int i=0;i<4;i++){Sleep(5);reinterpret_cast<void(GAME_CALL*)()>(base+0x22264D0)();}memcpy(&v,base+0xABBEF40,4);return v-u;};
        base[0x7446279]=1;assert(!world());
        for(int k:{dUp,dDown,dDown,dLeft,dRight,dDown}) {tap(k);assert(!world()&&base[0x7446279]==1&&base[0xABBE2E1]==1);}
        // The game runs no ticks in Photo Mode: this and all below must work without them.
        for(int i=0;i<110;i++) {Sleep(30);frame(orbit);}assert(logged.find("pause state: ")!=std::string::npos);
        assert(!world());base[0x7446279]=0;assert(world()>0);
        // Lights, in the game's own layout, with one free entry its "add light" will reuse.
        alignas(16) static uint8_t manager[0x60],lights[4][0x90];
        void* m1=manager;void* l1=lights;memcpy(base+0xA02D000,&m1,8);memcpy(manager+0x28,&l1,8);
        manager[0]=2;manager[0x20]=4;manager[0x24]=3;
        const uint32_t none=0x1FFFF;memcpy(manager+0x48,&none,4);memcpy(base+0x691D518,&none,4);jump(0x235F960,(void*)applyLight);
        auto lamp=[&](int i,Vec v,float bright){memset(lights[i],0,0x90);memcpy(lights[i]+0x10,&v,12);const float d[]={1,0,0};memcpy(lights[i]+0x20,d,12);lights[i][0x40]=1;memcpy(lights[i]+0x48,&bright,4);lights[i][0x78]=uint8_t(50+i);};
        auto spot=[&](int i){Vec v;memcpy(&v,lights[i]+0x10,12);return v;};
        lamp(0,{103,200,31},5);lamp(1,{100,204,32},7);lamp(2,{0,0,0},0);lights[2][0x7F]=1;
        frame(orbit);while(!has("<  1")) tap(dUp);
        tap(x);assert(has("SAVED 2 LIGHTS")&&has("(2 LIGHTS)")&&!locked);
        // Elsewhere, facing 90 degrees further left, with one light: the second is added back.
        player={500,-600,10};heading=1.5707963f;tickFn(nullptr,0);lamp(0,{1,2,3},1);lights[1][0x7F]=1;
        tap(a);assert(has("LOADED 2 LIGHTS")&&!locked);
        Vec s0=spot(0),s1=spot(1);printf("  lights at %.1f %.1f %.1f and %.1f %.1f %.1f\n",s0.x,s0.y,s0.z,s1.x,s1.y,s1.z);
        assert(near2(s0.x,500)&&near2(s0.y,-597)&&near2(s0.z,11)&&near2(s1.x,496)&&near2(s1.y,-600)&&near2(s1.z,12));
        Vec aim;memcpy(&aim,lights[0]+0x20,12);assert(near2(aim.x,0)&&near2(aim.y,1));
        assert(!lights[1][0x7F]&&lights[0][0x80]&&lights[0][0x81]&&lights[1][0x78]==51&&lights[2][0x7F]);
        // The rest goes through the game's own light update. A script that writes its old values
        // every frame loses, and the lights the game shows never flicker back.
        lightFrame();
        auto script=[&]{const Vec v{1,2,3};const float b1=1;memcpy(lights[0]+0x10,&v,12);memcpy(lights[0]+0x48,&b1,4);lights[0][0x80]=lights[0][0x81]=1;};
        lamp(0,{1,2,3},1);memset(lights[1],0,0x90);lights[1][0x7F]=1;
        lightFrame();set(a,0,0);frame(orbit);set(0,0,0);
        const std::string loaded="0:500,-597,11 b5 v1|1:496,-600,12 b7 v1|";
        for(int i=0;i<40;i++) {frame(orbit);script();lightFrame();if(!i) assert(applied==loaded);else assert(applied==loaded.substr(0,loaded.find('|')+1));Sleep(30);}
        frame(orbit);printf("  after the script: %s\n",applied.c_str());
        assert(logged.find("2 of 2 lights as loaded, 2 on, 2 values held")!=std::string::npos);
        // The player's own change in the menu stays, also while the script repeats it.
        for(int i=0;i<5;i++) {const float b9=9;script();memcpy(lights[0]+0x48,&b9,4);lightFrame();assert(applied=="0:500,-597,11 b9 v1|");}
        // A light the game deletes is left alone.
        lights[0][0x7F]=1;lightFrame();script();lightFrame();assert(spot(0).x==1);
        // Without a script writing, an edit back to the very old value stays too.
        lamp(0,{1,2,3},1);lightFrame();set(a,0,0);frame(orbit);set(0,0,0);lightFrame();assert(spot(0).x>499);
        for(int i=0;i<35;i++) {Sleep(30);frame(orbit);lightFrame();}script();lightFrame();assert(spot(0).x==1);
        // Saving with every light off is refused, the old preset stays.
        lights[0][0x40]=lights[1][0x40]=0;lightFrame();set(x,0,0);frame(orbit);set(0,0,0);lightFrame();frame(orbit);
        assert(has("NO LIGHT IS ON")&&has("(2 LIGHTS)")&&!locked);
        for(int i=0;i<36;i++) {Sleep(30);frame(orbit);}            // back to doing it without the update
        // More lights than the preset: the extra one is switched off, not removed.
        lamp(2,{9,9,9},3);frame(orbit);tap(a);assert(!lights[2][0x40]&&!lights[2][0x7F]);
        tap(dRight);assert(has("<  2  (EMPTY)"));tap(a);assert(has("THIS PRESET IS EMPTY"));tap(dLeft);
        manager[0x24]=0;tap(x);assert(has("NO LIGHTS TO SAVE")&&has("(2 LIGHTS)"));
        memset(base+0xA02D000,0,8);frame(orbit);tap(a);assert(has("OPEN LIGHTING ONCE"));
        // Circle closes it, and the game never sees that press.
        set(b,0,0);assert(!held());frame(orbit);assert(!has("EXTENDED|"));set(b,0,0);assert(!held());set(0,0,0);
        assert(tap(b)==1u<<5);
        assert(logged.find("LOADED 2 LIGHTS")!=std::string::npos&&logged.find("extra tab closed")!=std::string::npos);
        // Reopening Photo Mode resets the lens.
        Sleep(160);freshCamera=true;frame(orbit);freshCamera=false;frame(orbit);assert(near2(number(0x70),lens));
    }
    if(!photoHalf) puts("in step with the stock menu:");
    if(!photoHalf) {
        constexpr int dUp=0x40,dDown=0x80,dLeft=0x100,dRight=0x200;
        auto number=[&](size_t at){float v;memcpy(&v,camera+at,4);return v;};
        auto now=[&](int i){float v;memcpy(&v,director+0x390+i*4,4);return v;};
        auto roll=[&]{return std::atan2(-number(0x28),number(0x48))*57.29578f;};
        // The menu script: hands its eight numbers to the game's real native.
        alignas(8) float menu[8]={pan,.1f,.4f,.5f,.5f,.5f,.2f,.3f};
        auto send=[&]{uint64_t args[2]={uint64_t(menu),0},out=0;struct {uint64_t* a;uint64_t* r;int32_t n;} c{args,&out,2};
            reinterpret_cast<void(GAME_CALL*)(void*)>(base+0x45070E0)(&c);assert(!locked);};
        auto rest=[&](int frames){for(int i=0;i<frames;i++) {Sleep(10);frame(orbit);}};
        auto hold=[&](int k,int frames){set(options|k,0,0);rest(frames);set(0,0,0);frame(orbit);};
        auto reopen=[&]{Sleep(160);freshCamera=true;frame(orbit);freshCamera=false;frame(orbit);};
        const float saved[8]={pan,.1f,70,distance};
        if(stepPart) {
        obeys=true;
        // Both directions of the settings, and limits that do not tell the real scale.
        for(int kind=0;kind<3;kind++) {
            fovAt0=20;fovAt1=80;rollAt0=-45;rollAt1=45;
            const float told[4]={20,80,-45,45};memcpy(director+0x3D8,told,16);
            if(kind==1) {fovAt0=80;fovAt1=20;rollAt0=45;rollAt1=-45;}
            if(kind==2) {fovAt0=15;fovAt1=60;rollAt0=-30;rollAt1=30;}
            menu[4]=menu[5]=.5f;send();reopen();send();frame(orbit);
            const float began=number(0x70);assert(std::fabs(roll())<.1f);
            hold(dDown,60);const float wide=number(0x70);assert(wide>began+8&&wide<began+30);
            rest(150);printf("  %d: view %.1f -> %.1f, setting %.3f\n",kind,began,number(0x70),now(4));
            const float own=fovAt0+(fovAt1-fovAt0)*now(4);
            assert(std::fabs(number(0x70)-wide)<.1f);                      // the picture does not move
            if(kind<2||wide<59) assert(std::fabs(own-wide)<.1f);           // and the game's setting is the same
            hold(dRight,40);const float tilt=roll();assert(tilt>7&&tilt<25);rest(150);
            assert(std::fabs(roll()-tilt)<.2f&&std::fabs(rollAt0+(rollAt1-rollAt0)*now(5)-tilt)<.2f);
            // The menu changes something else with its old numbers: it gets ours, nothing jumps.
            const float ours4=now(4),ours5=now(5);menu[2]=.6f;send();frame(orbit);
            assert(menu[4]==ours4&&menu[5]==ours5&&now(4)==ours4&&now(2)==.6f&&std::fabs(number(0x70)-wide)<.1f);
            send();assert(now(4)==ours4);
            // The same from a script that keeps its old numbers elsewhere.
            // Then the player uses the stock slider: exactly that counts, also the old value.
            menu[4]=.5f;send();frame(orbit);assert(now(4)==.5f&&std::fabs(number(0x70)-began)<.05f&&std::fabs(roll()-tilt)<.2f);
            menu[5]=.5f;send();frame(orbit);assert(std::fabs(roll())<.1f);
            // Our buttons go on from there.
            hold(dUp,20);assert(number(0x70)<began-2);rest(60);
            const float before=now(4);for(int i=0;i<5;i++) {menu[4]=.5f;send();frame(orbit);assert(now(4)==before);}
            menu[4]=.7f;send();frame(orbit);assert(now(4)==.7f&&std::fabs(number(0x70)-(fovAt0+(fovAt1-fovAt0)*.7f))<.05f);
        }
        // Past the end of the game's range the rest is added, until the stock slider moves.
        fovAt0=20;fovAt1=80;rollAt0=-45;rollAt1=45;menu[4]=menu[5]=.5f;send();reopen();send();
        hold(dDown,420);assert(near2(number(0x70),130)&&now(4)==1);rest(150);assert(near2(number(0x70),130));
        hold(dUp,5);assert(number(0x70)<130&&number(0x70)>120&&now(4)==1);
        hold(dRight,250);assert(roll()>55&&now(5)==1);hold(dLeft,500);assert(std::fabs(roll())<.1f);rest(60);assert(std::fabs(now(5)-.5f)<.003f);
        send();menu[4]=.25f;send();frame(orbit);assert(std::fabs(number(0x70)-35)<.05f);
        obeys=false;memset(director+0x3D8,0,16);memcpy(director+0x390,saved,32);reopen();
        }
        if(mainPart) {

        // Loaded lights: the menu's "add light" is the game's real native.
        alignas(16) static uint8_t manager[0x60],lights[8][0x90];
        void* m1=manager;void* l1=lights;memcpy(base+0xA02D000,&m1,8);memcpy(manager+0x28,&l1,8);
        manager[0]=2;manager[0x20]=8;manager[0x24]=4;const uint32_t none=0x1FFFF;memcpy(manager+0x48,&none,4);
        for(auto& l:lights) l[0x7F]=1;
        player={100,200,30};heading=0;tickFn(nullptr,0);
        auto add=[&]{uint64_t arg=0,out=99;struct {uint64_t* a;uint64_t* r;int32_t n;} c{&arg,&out,0};reinterpret_cast<void(GAME_CALL*)(void*)>(base+0x44FBE80)(&c);assert(!locked);return int(out);};
        auto drop=[&](int i){uint64_t arg=uint64_t(i),out=0;struct {uint64_t* a;uint64_t* r;int32_t n;} c{&arg,&out,1};reinterpret_cast<void(GAME_CALL*)(void*)>(base+0x4505770)(&c);};
        // What the menu does to a light it believes is new, and keeps doing.
        auto usual=[&](int i,Vec at,float bright){memcpy(lights[i]+0x10,&at,12);memcpy(lights[i]+0x48,&bright,4);lights[i][0x40]=1;lights[i][0x80]=lights[i][0x81]=1;};
        auto press=[&](int k){set(k,0,0);frame(orbit);set(0,0,0);frame(orbit);lightFrame();};
        auto has=[&](const char* s){guideFrame();return drawn.find(s)!=std::string::npos;};
        set(options,0,0);set(options|0x800,0,0);set(0,0,0);frame(orbit);while(!has("<  1")) press(dUp);
        press(4);assert(has("LOADED 2 LIGHTS - FILL 2 EMPTY SLOTS"));press(8);
        lightFrame();const std::string both="0:103,200,31 b5 v1|1:100,204,32 b7 v1|";printf("  loaded %s\n",applied.c_str());
        assert(!lights[0][0x7F]&&!lights[1][0x7F]&&lights[2][0x7F]);
        auto lit=[&](int i){Vec v;float b;memcpy(&v,lights[i]+0x10,12);memcpy(&b,lights[i]+0x48,4);return std::tuple(v.x,v.y,v.z,b);};
        assert(lit(0)==std::tuple(103.f,200.f,31.f,5.f)&&lit(1)==std::tuple(100.f,204.f,32.f,7.f));
        assert(add()==0);usual(0,{1,1,1},1);frame(orbit);lightFrame();
        assert(applied.starts_with("0:103,200,31 b5 v1|"));                   // never shown as a new light
        for(int i=0;i<30;i++) {Sleep(20);usual(0,{1,1,1},1);frame(orbit);lightFrame();assert(applied=="0:103,200,31 b5 v1|");}
        usual(0,{1,3,1},1);lightFrame();assert(applied=="0:103,202,31 b5 v1|");  // moved from where it is
        usual(0,{1,3,1},1);lightFrame();assert(applied=="0:103,202,31 b5 v1|");
        usual(0,{1,3,1},4);lightFrame();assert(applied=="0:103,202,31 b4 v1|");  // brightness as in the menu
        // The second is set up once by the menu and then left alone.
        assert(add()==1);usual(1,{1,1,1},1);
        for(int i=0;i<30;i++) {Sleep(20);usual(0,{1,3,1},4);frame(orbit);lightFrame();assert(lit(1)==std::tuple(100.f,204.f,32.f,7.f));}
        usual(1,{100,204,32},2);lightFrame();assert(lit(1)==std::tuple(100.f,204.f,32.f,2.f));
        const int third=add();assert(third==2);usual(2,{8,8,8},3);frame(orbit);lightFrame();assert(lit(2)==std::tuple(8.f,8.f,8.f,3.f)); // really new
        drop(0);assert(lights[0][0x7F]);frame(orbit);lightFrame();assert(add()==0);usual(0,{6,6,6},6);lightFrame();assert(lit(0)==std::tuple(6.f,6.f,6.f,6.f));
        // Closing Photo Mode forgets lights nobody took.
        for(auto& l:lights) l[0x7F]=1;
        set(options,0,0);set(options|0x800,0,0);set(0,0,0);frame(orbit);press(4);assert(has("FILL 2 EMPTY SLOTS"));press(8);
        Sleep(500);tickFn(nullptr,0);for(auto& l:lights) l[0x7F]=1;
        frame(orbit);assert(add()==0);usual(0,{7,7,7},7);frame(orbit);lightFrame();assert(lit(0)==std::tuple(7.f,7.f,7.f,7.f));
        memset(base+0xA02D000,0,8);frame(orbit);
        assert(logged.find("the menu took loaded light 1, 0 left")!=std::string::npos);
        }
    }
    if(photoHalf) puts("high-resolution photo:");
    if(photoHalf) {
        // A real window shows what the camera sees, and the plugin photographs it through Windows.
        constexpr int w=640,h=360,a=4,b=8,dUp=0x40,dRight=0x200,rb=0x800;
#ifdef _WIN32
        WNDCLASSW kind{};kind.lpfnWndProc=DefWindowProcW;kind.hInstance=GetModuleHandleW(nullptr);kind.lpszClassName=L"PhotoTest";RegisterClassW(&kind);
        const HWND window=CreateWindowExW(0,L"PhotoTest",L"Photo test",WS_POPUP,40,40,w,h,nullptr,nullptr,kind.hInstance,nullptr);assert(window);
        SetWindowPos(window,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_SHOWWINDOW);
        // An empty overlay over it, like VISE's menu: the photo must be of the game.
        const HWND overlay=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE,L"PhotoTest",L"Overlay",WS_POPUP,40,40,w,h,window,nullptr,kind.hInstance,nullptr);assert(overlay);
        SetLayeredWindowAttributes(overlay,0,0,LWA_ALPHA);
        SetWindowPos(overlay,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_SHOWWINDOW);
#endif
        using hires::V3;
        auto axis=[&](size_t at){V3 v;memcpy(&v,camera+at,12);return v;};
        auto lens=[&]{float v;memcpy(&v,camera+0x70,4);return v;};
        lookNow={-.8f,.55f,.2f};set(0,0,0);
        hires::Basis home;float homeFov=0;hires::Image picture;std::vector<uint8_t> shown(0x54);int views=0;
        // The lens: a little out of focus in one part, more so when zoomed in, clear at aperture 1.
        const float opening=.4f;memcpy(director+0x398,&opening,4);memcpy(director+0x3B8,&opening,4);
        constexpr float haze=3;float seenOpening=-1;
        auto aperture=[&]{float v;memcpy(&v,camera+0x6F30,4);return v;};
        auto show=[&] {                                              // one frame of the "game"
#ifdef _WIN32
            MSG m;while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&m);
#endif
            frame(orbit);
            if(memcmp(shown.data(),camera+0x20,0x54)||picture.data.empty()||aperture()!=seenOpening) {
                seenOpening=aperture();
                memcpy(shown.data(),camera+0x20,0x54);views++;
                auto local=[&](V3 v){return V3{hires::dot(v,home.right),hires::dot(v,home.front),hires::dot(v,home.up)};};
                const hires::Basis seenBy{local(axis(0x20)),local(axis(0x30)),local(axis(0x40))};
                const float tall=std::tan(lens()*3.14159265f/360);
                const float zoom=homeFov>0?std::tan(homeFov*3.14159265f/360)/tall:1;
                picture=testScene::shoot(seenBy,tall*w/h,tall,w,h,1,.25f,seenOpening>.99f?0:haze*zoom*zoom);
            }
#ifdef _WIN32
            BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB};
#endif
            // One changing pixel, so that Windows sees a new picture every frame, like a game's.
            static uint8_t beat;picture.at(0,0)[0]=++beat;
#ifdef _WIN32
            const HDC dc=GetDC(window);SetDIBitsToDevice(dc,0,0,w,h,0,0,0,h,picture.data.data(),&info,DIB_RGB_COLORS);GdiFlush();ReleaseDC(window,dc);
#else
            present(picture);
#endif
            Sleep(8);
        };
        auto has=[&](const char* text){guideFrame();return drawn.find(text)!=std::string::npos;};
        auto openTab=[&]{show();set(options,0,0);set(options|rb,0,0);set(0,0,0);show();};
        auto tap=[&](int k){set(k,0,0);show();set(0,0,0);show();};
        set(options|dRight,0,0);for(int i=0;i<40;i++) {Sleep(10);frame(orbit);}set(0,0,0);   // tilted on purpose
        frame(orbit);home={axis(0x20),axis(0x30),axis(0x40)};homeFov=lens();
        const auto c1=hires::cross(home.right,home.front);assert(hires::dot(c1,home.up)>.999f);   // the axes are what the maths expects
        const std::vector<uint8_t> resting(camera+0x20,camera+0x74);
        auto rested=[&] {                                            // as before the photo, but for the test's own noise
            float was[21],is[21];memcpy(was,resting.data(),84);memcpy(is,camera+0x20,84);
            for(int i=0;i<21;i++) if(i%4!=3 && std::fabs(was[i]-is[i])>1e-3f) return false;
            return !memcmp(&was[15],&is[15],4)&&was[20]==is[20];
        };
        openTab();tap(dUp);
        while(!has("A / CROSS  TAKE PHOTO")) tap(dUp);
        assert(has("HIGH-RES PHOTO")&&has("2X  (5120 X 2880)"));tap(dRight);assert(has("4X  (10240 X 5760)"));tap(dRight);
        auto take=[&](int scale,const char* ending) {
            views=0;const auto before=logged.size();const auto from=GetTickCount64();
            set(a,0,0);show();set(0,0,0);show();
            assert(has("PHOTO IN 4"));
            bool still=false;
            while(logged.find(ending,before)==std::string::npos) {
                assert(GetTickCount64()-from<70000);
                raw={0,0,1,1,1,.9f,.9f};padFrame();show();                 // someone leans on the sticks
                if(memcmp(resting.data()+0x50,camera+0x70,4)) {
                    still=true;float look[2];memcpy(look,pad+0x40,8);uint32_t held;memcpy(&held,pad+0x30,4);
                    assert(!look[0]&&!look[1]&&!held);guideFrame();if(!drawn.empty()&&!drawn.starts_with("SAVING PHOTO")) {printf("  drawn: %s\n",drawn.c_str());assert(false);}
                }
            }
            set(0,0,0);show();show();
            assert(still);assert(aperture()==opening);assert(rested());     // exactly as before
            assert(has(ending));
            printf("  %dx: %d views, %.1f s\n",scale,views,double(GetTickCount64()-from)/1000);
        };
        auto check=[&](int scale) {
#ifdef _WIN32
            Gdiplus::GdiplusStartupInput input;ULONG_PTR token;assert(Gdiplus::GdiplusStartup(&token,&input,nullptr)==Gdiplus::Ok);
#endif
            bool found=false;
            for(auto& file:std::filesystem::directory_iterator(photos)) {
                const auto name=file.path().filename().wstring();
                if(name.find(std::to_wstring(scale)+L"x.png")==std::wstring::npos) continue;
                found=true;
                hires::Image made;
#ifdef _WIN32
                Gdiplus::Bitmap bitmap(file.path().c_str());assert(int(bitmap.GetWidth())==w*scale&&int(bitmap.GetHeight())==h*scale);
                Gdiplus::BitmapData bits;Gdiplus::Rect all(0,0,w*scale,h*scale);assert(bitmap.LockBits(&all,Gdiplus::ImageLockModeRead,PixelFormat32bppRGB,&bits)==Gdiplus::Ok);
                made.size(w*scale,h*scale);for(int y=0;y<h*scale;y++) memcpy(made.at(0,y),static_cast<uint8_t*>(bits.Scan0)+ptrdiff_t(y)*bits.Stride,size_t(w)*scale*4);
                bitmap.UnlockBits(&bits);
#else
                readPng(file.path().string(),made);assert(made.w==w*scale&&made.h==h*scale);
#endif
                const float tall=std::tan(homeFov*3.14159265f/360),wide=tall*w/h;
                const auto truth=testScene::shoot({},wide,tall,w*scale,h*scale,1,.25f,0),plain=testScene::shoot({},wide,tall,w,h,1,.25f,haze);
                const float split=.5f+.5f*-.35f/wide;const double soft=testScene::error(made,truth,.03f,split-.03f),clear=testScene::error(made,truth,split+.03f,.97f);
                printf("  slightly out of focus part: error %.2f, in focus %.2f\n",soft,clear);
                const auto stretched=hires::join({},plain,{},wide,tall,scale);
                // Against the same area of a stretched screenshot: a ratio to the sharp area changes with the tilt of each run.
                const double e=testScene::error(made,truth,0,1),s=testScene::error(stretched,truth,0,1),softStretched=testScene::error(stretched,truth,.03f,split-.03f);
                printf("  out of focus part of a stretched screenshot: %.2f\n",softStretched);
                printf("  file %dx%d: error %.2f, stretched screenshot %.2f\n",made.w,made.h,e,s);
                assert(e<s*.8 && soft<softStretched*.65 && softStretched*.65<11);
            }
            assert(found);
#ifdef _WIN32
            Gdiplus::GdiplusShutdown(token);
#endif
        };
        // "photo2" and "photo4" do half of it each.
        if(!only4) {take(2,"PHOTO SAVED  1280 X 720");for(int i=0;i<100;i++) show();check(2);openTab();}
        if(!only2) {
        tap(dRight);take(4,"PHOTO SAVED  2560 X 1440");check(4);
        // Circle stops it, and does not reach the game.
        openTab();set(a,0,0);show();set(0,0,0);
        for(const auto from=GetTickCount64();lens()==homeFov;show()) assert(GetTickCount64()-from<20000);
        set(b,0,0);{uint32_t held;memcpy(&held,pad+0x30,4);assert(!held);}
        for(const auto from=GetTickCount64();!has("PHOTO CANCELLED");show()) assert(GetTickCount64()-from<5000);
        set(b,0,0);{uint32_t held;memcpy(&held,pad+0x30,4);assert(!held);}
        set(0,0,0);show();show();assert(rested());
        // Leaving Photo Mode half way must not leave anything behind either.
        openTab();set(a,0,0);show();set(0,0,0);
        for(const auto from=GetTickCount64();lens()==homeFov;show()) assert(GetTickCount64()-from<20000);
        Sleep(1200);tickFn(nullptr,0);assert(logged.find("PHOTO STOPPED - PHOTO MODE CLOSED")!=std::string::npos);
        frame(orbit);frame(orbit);assert(lens()==homeFov);
        }
#ifdef _WIN32
        DestroyWindow(overlay);DestroyWindow(window);
#endif
        lookNow={-1,0,0};frame(orbit);
    }
    puts("free camera in first person:");
    standing=static_cast<uint8_t*>(_aligned_malloc(0x1000,32));memset(standing,0,0x1000);
    {
        const uint64_t table=uint64_t(base)+0x63D95C0;memcpy(standing,&table,8);
        const float wide[]={-3.1f,3.1f,0,0,-1.5f,1.5f};memcpy(standing+0xC30,wide,24);
        const float turn[]={0,0,0,1};memcpy(standing+0xC20,turn,16);
        const float angles[]={.7f,.4f};memcpy(standing+0xC60,angles,8);
        standing[0xC6C]=1;pack(standing+0x50,{50,60,7});
        auto walk=[&](float x,float y){set(0,x,y);Vec v{};for(int i=0;i<30;i++){Sleep(10);v=standingFrame();}set(0,0,0);return v;};
        auto press=[&]{Sleep(160);set(share,0,0);Vec v=standingFrame();set(0,0,0);standingFrame();return v;};
        Vec a=standingFrame();assert(near2(a.x,50)&&near2(a.y,60)&&near2(a.z,7));
        a=walk(0,1);assert(near2(a.x,50)&&near2(a.y,60)&&near2(a.z,7));
        a=press();assert(near2(a.x,50)&&near2(a.y,60)&&near2(a.z,7));
        a=walk(0,1);
        Vec ahead;memcpy(&ahead,standing+0x30,12);                      // it must move along its own front axis
        const float gone=(a.x-50)*ahead.x+(a.y-60)*ahead.y+(a.z-7)*ahead.z;
        const float total=std::sqrt((a.x-50)*(a.x-50)+(a.y-60)*(a.y-60)+(a.z-7)*(a.z-7));
        printf("  moved %.2f m, %.2f m of it forward\n",total,gone);
        assert(gone>1&&gone<2.5f&&std::fabs(gone-total)<.02f);
        a=press();assert(near2(a.x,50)&&near2(a.y,60)&&near2(a.z,7));  // back exactly where it was
    }
    tickFn(nullptr,0);
    boomHits=true;
    Vec g=frame(other,false);
    printf("  other camera type: x=%.3f flag=%d (still collides)\n",g.x,camera[0x5C10+0x116C]&1);
    assert(std::fabs(g.x-102)<.01f && (camera[0x5C10+0x116C]&1));
    stop(&h);assert(!hooks&&!ticks&&!huds);
#ifdef _WIN32
    assert(padEntry()==base+0x7A4150);                                // and the runner's function stays
    if(runnerFirst||runnerLast) {assert(base[0x7A4150]==0xE9&&runnerCalls>100);assert(logged.find("controller found, read by the runner")!=std::string::npos);}
    else assert(logged.find("controller found\n")!=std::string::npos);
    {   // Someone else is in the function table: nothing may change.
        void* theirs=reinterpret_cast<void*>(&runnerPad);void* stock=base+0x7A4150;
        memcpy(base+padSlot,&theirs,8);assert(init(&h,&info)==VISE_ERR_UNAVAILABLE && !hooks && !ticks && padEntry()==theirs);
        memcpy(base+padSlot,&stock,8);
    }
#endif
    puts("after unload:");run(false);

    for(failAt=0;failAt<hookCount;failAt++) assert(init(&h,&info)==refused(VISE_ERR_UNAVAILABLE) && !hooks && !ticks);
    failAt=-1;
    if(!mainPart) {printf("Part \"%s\" passed.\n",argv[3]);return 0;}
    // Presets and speeds survive a restart.
    assert(init(&h,&info)==VISE_OK);frame(orbit);Sleep(10);frame(orbit);
    raw={1,0,0,0,0,0,0};padFrame();raw.buttons=0x801;padFrame();raw={};padFrame();frame(orbit);guideFrame();
    printf("  after restart: %s\n",drawn.c_str());assert(drawn.find("(2 LIGHTS)")!=std::string::npos&&drawn.find("90%")!=std::string::npos);
    stop(&h);assert(!hooks);
    collisionSaved[0]^=1;assert(init(&h,&info)==refused(VISE_ERR_NOT_FOUND) && !hooks);collisionSaved[0]^=1;
    h.abi_minor=5;assert(init(&h,&info)==refused(VISE_ERR_ABI_MISMATCH) && !hooks);
    puts("Native Photo Mode tests passed.");
}
