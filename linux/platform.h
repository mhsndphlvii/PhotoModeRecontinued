// What native_photo.cpp needs from the system, on Linux under PengVIn: the few Windows calls it
// uses, the game's picture (from PengVIn's frame grab) and PNG files.
#pragma once
#include "../hires.h"
#include "include/pengvin_mod.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <stdexcept>
#include <string>
#include <strings.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <zlib.h>

// The game is Windows code. What it calls, and what we call in it, uses the Windows convention.
#define GAME_CALL __attribute__((ms_abi))

using ULONGLONG=unsigned long long;
using LONGLONG=long long;
struct LARGE_INTEGER {LONGLONG QuadPart;};
struct RECT {long left,top,right,bottom;};
inline LONGLONG nanoseconds() {timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1000000000LL+t.tv_nsec;}
inline ULONGLONG GetTickCount64() {return ULONGLONG(nanoseconds()/1000000);}
inline void QueryPerformanceFrequency(LARGE_INTEGER* out) {out->QuadPart=1000000000;}
inline void QueryPerformanceCounter(LARGE_INTEGER* out) {out->QuadPart=nanoseconds();}
inline void Sleep(unsigned ms) {
    timespec left{time_t(ms/1000),long(ms%1000)*1000000};
    while(nanosleep(&left,&left)&&errno==EINTR) {}
}
inline int _strnicmp(const char* a,const char* b,size_t n) {return strncasecmp(a,b,n);}
constexpr int THREAD_PRIORITY_BELOW_NORMAL=5;
inline int GetCurrentThread() {return int(syscall(SYS_gettid));}
inline void SetThreadPriority(int thread,int nice) {setpriority(PRIO_PROCESS,id_t(thread),nice);}

namespace platform {
extern const pengvin_host_api_t* pengvin;
std::string settingsFile();                                         // empty: nowhere to keep them
}

namespace shot {
inline void keepLoaded() {}
// PengVIn has one window, so this only tells whether it has shown a picture yet.
using HWND=bool;
inline bool extent(uint32_t& w,uint32_t& h) {
    const auto& gpu=platform::pengvin->gpu_ext;
    return gpu.card_grab_last_extent(gpu.ctx,&w,&h);
}
inline HWND gameWindow() {uint32_t w,h;return extent(w,h);}

// The game's own picture with its own menus. Nothing a mod or PengVIn draws over it is in it.
class Window {
    struct Taken {hires::Image* out;uint32_t want;bool ok;};
    static void take(uintptr_t user,uint32_t number,uint32_t w,uint32_t h,bool,const uint32_t (*)[4],const uint8_t* rgba,size_t size) {
        auto& t=*reinterpret_cast<Taken*>(user);
        if(number!=t.want||!rgba||!w||!h||w>32768||h>32768||size<size_t(w)*h*4) return;
        t.out->size(int(w),int(h));
        uint8_t* to=t.out->data.data();
        for(size_t i=0,n=size_t(w)*h;i<n;i++,to+=4,rgba+=4) {to[0]=rgba[2];to[1]=rgba[1];to[2]=rgba[0];to[3]=255;}
        t.ok=true;
    }
public:
    explicit Window(HWND) {}
    // The next picture shown after this call.
    bool read(hires::Image& out,ULONGLONG timeout=1500) {
        const auto& gpu=platform::pengvin->gpu_ext;
        static uint32_t number=0;                                   // one photo at a time, so one thread
        Taken t{&out,0,false};
        auto ask=[&]{if(!++number) ++number;t.want=number;gpu.card_grab_request_cropped(gpu.ctx,number,false,nullptr);};
        ask();
        for(const auto from=GetTickCount64();GetTickCount64()-from<timeout;Sleep(2)) {
            if(!gpu.card_grab_has_ready(gpu.ctx)) continue;
            const uint32_t asked=t.want;
            gpu.card_grab_take_cropped(gpu.ctx,[](uintptr_t user,uint32_t n,uint32_t w,uint32_t h,bool r,const uint32_t (*rect)[4],const uint8_t* rgba,size_t size) {
                try {take(user,n,w,h,r,rect,rgba,size);} catch(...) {}   // no memory: as if there was no picture
                if(auto& t=*reinterpret_cast<Taken*>(user);!t.ok&&n==t.want) t.want=0;
            },reinterpret_cast<uintptr_t>(&t));
            if(t.ok) return true;
            if(!t.want) ask(); else t.want=asked;                   // that frame could not be read: the next one
        }
        return false;
    }
};

// 8-bit RGB, written beside and moved over, so nobody sees half a picture.
inline bool writePng(const std::string& path,const hires::Image& image) {
    const std::string part=path+".part";
    FILE* f=fopen(part.c_str(),"wbe");
    if(!f) return false;
    bool ok=true;
    auto number=[](uint8_t* to,uint32_t v){for(int i=0;i<4;i++) to[i]=uint8_t(v>>(24-8*i));};
    auto chunk=[&](const char* kind,const uint8_t* data,size_t size) {
        uint8_t head[8],tail[4];number(head,uint32_t(size));memcpy(head+4,kind,4);
        uLong sum=crc32(0,head+4,4);if(size) sum=crc32(sum,data,uInt(size));
        number(tail,uint32_t(sum));
        ok=ok&&fwrite(head,8,1,f)==1&&(!size||fwrite(data,size,1,f)==1)&&fwrite(tail,4,1,f)==1;
    };
    ok=fwrite("\x89PNG\r\n\x1a\n",8,1,f)==1;
    uint8_t header[13]{};number(header,uint32_t(image.w));number(header+4,uint32_t(image.h));header[8]=8;header[9]=2;
    chunk("IHDR",header,13);
    const uint8_t srgb=0;chunk("sRGB",&srgb,1);
    z_stream z{};
    if(deflateInit2(&z,4,Z_DEFLATED,15,9,Z_FILTERED)!=Z_OK) ok=false;
    else {
        const size_t row=size_t(image.w)*3;
        std::vector<uint8_t> above(row),now(row),line[3],out(1<<20);
        for(auto& l:line) l.resize(row+1);
        z.next_out=out.data();z.avail_out=uInt(out.size());
        for(int y=0;y<image.h&&ok;y++) {
            const uint8_t* p=image.at(0,y);
            for(size_t x=0;x<row;x+=3,p+=4) {now[x]=p[2];now[x+1]=p[1];now[x+2]=p[0];}
            // Of three ways to predict a row, the one that leaves the least.
            uint64_t left[3]{};
            constexpr uint8_t kinds[3]={1,2,4};
            for(int k=0;k<3;k++) line[k][0]=kinds[k];
            for(size_t x=0;x<row;x++) {
                const int a=x<3?0:now[x-3],b=above[x],c=x<3?0:above[x-3];
                const int pa=std::abs(b-c),pb=std::abs(a-c),pc=std::abs(a+b-2*c);
                const int guess[3]={a,b,pa<=pb&&pa<=pc?a:pb<=pc?b:c};
                for(int k=0;k<3;k++) {const uint8_t d=uint8_t(now[x]-guess[k]);line[k][x+1]=d;left[k]+=uint64_t(std::abs(int(int8_t(d))));}
            }
            auto& best=line[std::min_element(left,left+3)-left];
            z.next_in=best.data();z.avail_in=uInt(best.size());
            const bool last=y+1==image.h;
            for(;;) {
                const int r=deflate(&z,last?Z_FINISH:Z_NO_FLUSH);
                if(r==Z_STREAM_ERROR) {ok=false;break;}
                const bool done=last?r==Z_STREAM_END:!z.avail_in&&z.avail_out;
                if(!z.avail_out||(last&&done)) {
                    chunk("IDAT",out.data(),out.size()-z.avail_out);
                    z.next_out=out.data();z.avail_out=uInt(out.size());
                }
                if(done||!ok) break;
            }
            std::swap(above,now);
        }
        deflateEnd(&z);
    }
    chunk("IEND",nullptr,0);
    ok=!fclose(f)&&ok&&!rename(part.c_str(),path.c_str());
    if(!ok) unlink(part.c_str());
    return ok;
}

inline bool makeFolder(const std::string& path) {
    for(size_t at=1;at!=std::string::npos;) {
        at=path.find('/',at);
        const auto part=path.substr(0,at);
        if(mkdir(part.c_str(),0755)&&errno!=EEXIST&&errno!=EISDIR&&errno!=EROFS&&errno!=EACCES) return false;
        if(at!=std::string::npos) at++;
    }
    struct stat s;return !stat(path.c_str(),&s)&&S_ISDIR(s.st_mode)&&!access(path.c_str(),W_OK);
}
// The desktop's own pictures folder, which has another name in other languages.
inline std::string pictures() {
    const char* home=getenv("HOME");
    if(!home||*home!='/') return {};
    const char* config=getenv("XDG_CONFIG_HOME");
    const std::string list=(config&&*config=='/'?std::string(config):std::string(home)+"/.config")+"/user-dirs.dirs";
    std::string found;
    if(FILE* f=fopen(list.c_str(),"re")) {
        char line[1024];
        while(fgets(line,sizeof line,f)) {
            constexpr char key[]="XDG_PICTURES_DIR=\"";
            const char* p=line+strspn(line," \t");
            if(strncmp(p,key,sizeof key-1)) continue;
            std::string v=p+sizeof key-1;
            const auto end=v.find('"');if(end==std::string::npos) continue;
            v.resize(end);
            if(v.starts_with("$HOME")) v=home+v.substr(5);
            if(v.starts_with("/")) found=v;
        }
        fclose(f);
    }
    while(found.size()>1&&found.back()=='/') found.pop_back();
    return found.empty()||found==home?std::string(home)+"/Pictures":found;    // switched off there: it names home
}
// Pictures/Photo Mode Recontinued/Photo 2026-12-23 14-05-09 4x.png, or empty.
inline std::string newFile(int scale) {
    const char* given=getenv("PHOTO_MODE_EXTENDED_FOLDER");
    std::string folder=given&&*given=='/'?given:pictures();
    if(folder.empty()) return {};
    if(!(given&&*given=='/')) folder+="/Photo Mode Recontinued";
    if(!makeFolder(folder)) return {};
    const time_t now=time(nullptr);tm t{};localtime_r(&now,&t);
    char name[96];snprintf(name,sizeof name,"/Photo %04d-%02d-%02d %02d-%02d-%02d %dx.png",t.tm_year+1900,t.tm_mon+1,t.tm_mday,t.tm_hour,t.tm_min,t.tm_sec,scale);
    return folder+name;
}
}
using shot::HWND;
inline bool GetClientRect(HWND,RECT* out) {
    uint32_t w=0,h=0;const bool known=shot::extent(w,h);
    *out={0,0,long(w),long(h)};return known;
}
