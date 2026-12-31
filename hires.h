// High-resolution photos: the frozen world is photographed in zoomed-in tiles, which are then
// put together into one picture with 2 or 4 times the screen's resolution. This file has the
// geometry and the image work, and knows nothing about the game.
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <thread>
#include <vector>

namespace hires {
struct Image {                                   // 8 bits per channel: blue, green, red, unused
    int w=0,h=0;
    std::vector<uint8_t> data;
    void size(int width,int height) {w=width;h=height;data.resize(size_t(w)*h*4);}
    const uint8_t* at(int x,int y) const {return data.data()+(size_t(y)*w+x)*4;}
    uint8_t* at(int x,int y) {return data.data()+(size_t(y)*w+x)*4;}
};
struct V3 {float x=0,y=0,z=0;};
inline float dot(V3 a,V3 b) {return a.x*b.x+a.y*b.y+a.z*b.z;}
inline V3 cross(V3 a,V3 b) {return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline V3 unit(V3 v) {const float l=std::sqrt(dot(v,v));return {v.x/l,v.y/l,v.z/l};}
struct Basis {V3 right{1,0,0},front{0,1,0},up{0,0,1};};

// A tile looks at the point (x,y) of the photo, both -1 to 1, y up. In the photo camera's own axes.
struct Aim {float x=0,y=0;};
inline Basis aimed(Aim a,float tanX,float tanY) {
    Basis b;
    b.front=unit({a.x*tanX,1,a.y*tanY});
    b.right=unit(cross(b.front,{0,0,1}));
    b.up=cross(b.right,b.front);
    return b;
}
// Neighbouring tiles overlap by about half, so none is needed up to its very edge.
inline std::vector<Aim> aims(int scale) {
    const int n=scale+1;
    const float edge=1-.9f/float(scale);
    std::vector<Aim> out;
    for(int j=0;j<n;j++) for(int i=0;i<n;i++) out.push_back({edge*(2*float(i)/float(n-1)-1),edge*(1-2*float(j)/float(n-1))});
    return out;
}
inline float zoomed(float fovDegrees,int scale) {
    constexpr float half=3.14159265f/360;
    return std::atan(std::tan(fovDegrees*half)/float(scale))/half;
}

inline void rows(int count,const std::function<void(int)>& work) {
    const int n=std::clamp(int(std::thread::hardware_concurrency())/2,1,8);
    std::atomic<int> next{0};
    std::vector<std::thread> threads;
    for(int t=0;t<n;t++) threads.emplace_back([&]{for(int y;(y=next++)<count;) work(y);});
    for(auto& t:threads) t.join();
}
struct Plane {
    int w=0,h=0;std::vector<float> v;
    Plane()=default;
    Plane(int width,int height):w(width),h(height),v(size_t(w)*h) {}
    float* row(int y) {return v.data()+size_t(y)*w;}
    const float* row(int y) const {return v.data()+size_t(y)*w;}
};
// Three box blurs, which is close to a Gaussian.
inline Plane blur(const Plane& in,float sigma) {
    const int r=std::max(1,int(std::lround((std::sqrt(4*sigma*sigma+1)-1)/2)));
    Plane a=in,b(in.w,in.h);
    const float n=1.f/float(2*r+1);
    for(int pass=0;pass<3;pass++) {
        rows(in.h,[&](int y) {
            const float* s=a.row(y);float* d=b.row(y);
            float sum=0;const int w=in.w;
            for(int i=-r;i<=r;i++) sum+=s[std::clamp(i,0,w-1)];
            for(int x=0;x<w;x++) {d[x]=sum*n;sum+=s[std::min(x+r+1,w-1)]-s[std::max(x-r,0)];}
        });
        constexpr int strip=64;                                 // columns, a strip at a time
        rows((in.w+strip-1)/strip,[&](int part) {
            const int x0=part*strip,x1=std::min(in.w,x0+strip),h=in.h;
            float sum[strip]{};
            for(int i=-r;i<=r;i++) {const float* s=b.row(std::clamp(i,0,h-1));for(int x=x0;x<x1;x++) sum[x-x0]+=s[x];}
            for(int y=0;y<h;y++) {
                float* d=a.row(y);const float *in1=b.row(std::min(y+r+1,h-1)),*out=b.row(std::max(y-r,0));
                for(int x=x0;x<x1;x++) {d[x]=sum[x-x0]*n;sum[x-x0]+=in1[x]-out[x];}
            }
        });
    }
    return a;
}
inline void cubic(float t,float (&w)[4]) {                          // Catmull-Rom
    const float t2=t*t,t3=t2*t;
    w[0]=.5f*(-t+2*t2-t3);w[1]=.5f*(2-5*t2+3*t3);w[2]=.5f*(t+4*t2-3*t3);w[3]=.5f*(t3-t2);
}
// Pixel centres are at whole numbers here.
inline void sample(const Image& in,float x,float y,float (&out)[3]) {
    x=std::clamp(x,-1.f,float(in.w));y=std::clamp(y,-1.f,float(in.h));
    const int ix=int(std::floor(x)),iy=int(std::floor(y));
    float wx[4],wy[4];cubic(x-float(ix),wx);cubic(y-float(iy),wy);
    out[0]=out[1]=out[2]=0;
    for(int j=0;j<4;j++) {
        const int py=std::clamp(iy+j-1,0,in.h-1);
        float line[3]{};
        for(int i=0;i<4;i++) {
            const uint8_t* p=in.at(std::clamp(ix+i-1,0,in.w-1),py);
            for(int c=0;c<3;c++) line[c]+=wx[i]*float(p[c]);
        }
        for(int c=0;c<3;c++) out[c]+=wy[j]*line[c];
    }
}
inline uint8_t toByte(float v) {return uint8_t(std::clamp(v+.5f,0.f,255.f));}

// Makes a tile agree with the plain photo on everything the plain photo can show: brightness,
// vignette and glow come from the photo, detail from the tile. Where the two differ in detail
// (lens blur, or a tile that is off) the photo wins. Returns how well they line up, -1 to 1,
// the part of the tile that had enough detail to tell, the part of the tile that was used, and how
// much brighter the photo is.
struct Match {float score=0,share=0,used=0,gain=1;};
inline constexpr float blurredBelow=.45f,sharpAbove=.7f;     // detail in the photo, compared with the tile
inline float ramp(float v,float from,float to) {const float t=std::clamp((v-from)/(to-from),0.f,1.f);return t*t*(3-2*t);}
inline Match settle(Image& tile,const Image& photo,Aim aim,float tanX,float tanY,int scale) {
    const int w=tile.w,h=tile.h;
    const float k=float(scale);
    const Basis b=aimed(aim,tanX,tanY);
    Plane own[3],wanted[3],ownBand(w,h),wantedBand(w,h);
    for(int c=0;c<3;c++) own[c]=wanted[c]=Plane(w,h);
    rows(h,[&](int y) {
        const float ty=(1-2*(float(y)+.5f)/float(h))*tanY/k;
        for(int x=0;x<w;x++) {
            const float tx=(2*(float(x)+.5f)/float(w)-1)*tanX/k;
            const float dx=b.front.x+b.right.x*tx+b.up.x*ty,dy=b.front.y+b.right.y*tx+b.up.y*ty,dz=b.front.z+b.right.z*tx+b.up.z*ty;
            float rgb[3];
            sample(photo,(dx/dy/tanX+1)*.5f*float(photo.w)-.5f,(1-dz/dy/tanY)*.5f*float(photo.h)-.5f,rgb);
            const uint8_t* p=tile.at(x,y);
            for(int c=0;c<3;c++) {own[c].row(y)[x]=float(p[c]);wanted[c].row(y)[x]=rgb[c];}
        }
    });
    // The game may set its exposure anew for a zoomed view, most of all at dusk, and make the whole tile
    // much brighter or darker. That goes first: the rest compares detail, which grows with brightness.
    float gains=0;
    for(int c=0;c<3;c++) {
        double o=0,v=0;
        for(size_t i=0;i<own[c].v.size();i+=3) {o+=own[c].v[i];v+=wanted[c].v[i];}
        const float gain=float(std::clamp((v+1)/(o+1),.1,10.));
        for(auto& p:own[c].v) p*=gain;
        gains+=gain/3;
    }
    constexpr float luma[3]={.114f,.587f,.299f};
    for(int c=0;c<3;c++) {
        const Plane ownMid=blur(own[c],.7f*k),wantedMid=blur(wanted[c],.7f*k);
        const Plane ownCoarse=blur(own[c],2.f*k),wantedCoarse=blur(wanted[c],2.f*k);
        for(size_t i=0;i<ownBand.v.size();i++) {
            ownBand.v[i]+=luma[c]*(ownMid.v[i]-ownCoarse.v[i]);
            wantedBand.v[i]+=luma[c]*(wantedMid.v[i]-wantedCoarse.v[i]);
        }
    }
    Plane oo(w,h),ww(w,h),ow(w,h);
    for(size_t i=0;i<oo.v.size();i++) {
        const float o=ownBand.v[i],v=wantedBand.v[i];
        oo.v[i]=o*o;ww.v[i]=v*v;ow.v[i]=o*v;
    }
    oo=blur(oo,4*k);ww=blur(ww,4*k);ow=blur(ow,4*k);
    double score=0;size_t told=0;
    for(size_t i=0;i<oo.v.size();i+=7) {
        const float most=std::max(oo.v[i],ww.v[i]);
        if(most<9) continue;
        score+=ow.v[i]/std::max(std::sqrt(std::max(oo.v[i]*ww.v[i],0.f)),1.f);told++;
    }
    std::vector<double> used(static_cast<size_t>(h));
    Plane use(w,h);
    rows(h,[&](int y) {
        for(int x=0;x<w;x++) {
            const float o=std::max(oo.row(y)[x],0.f),v=std::max(ww.row(y)[x],0.f),noise=3;
            const float alike=(ow.row(y)[x]+noise)/(std::sqrt(o*v)+noise),even=std::sqrt((std::min(o,v)+noise)/(std::max(o,v)+noise));
            // The tiles are taken without lens blur. Where the photo is a little softer, which shows
            // only when enlarged, the tile is used; where it is visibly blurred, the photo stays.
            const float t=ramp(alike,.3f,.55f)*ramp(even*std::min(1.f,alike/.85f),blurredBelow,sharpAbove);   // strong blur also changes the shapes
            use.row(y)[x]=t;used[size_t(y)]+=t;
        }
    });
    use=blur(use,2*k);                                                  // no hard edge between photo and tile
    // Brightness is compared only where both show the same thing. Leaves that look different up close
    // would otherwise darken what is around them: black blots between leaves, and a line in the sky.
    Plane trust(w,h),shift[3],level[3];                                 // level: the tile's own brightness around here
    for(size_t i=0;i<trust.v.size();i++) trust.v[i]=use.v[i]+.02f;
    const Plane trusted=blur(trust,8*k);
    for(int c=0;c<3;c++) {
        shift[c]=Plane(w,h);
        for(size_t i=0;i<trust.v.size();i++) shift[c].v[i]=trust.v[i]*(wanted[c].v[i]-own[c].v[i]);
        shift[c]=blur(shift[c],8*k);
        level[c]=Plane(w,h);
        for(size_t i=0;i<trust.v.size();i++) level[c].v[i]=trust.v[i]*own[c].v[i];
        level[c]=blur(level[c],8*k);
        for(size_t i=0;i<trust.v.size();i++) {
            const float t=std::max(trusted.v[i],.01f);
            shift[c].v[i]/=t;level[c].v[i]/=t;
        }
    }
    rows(h,[&](int y) {
        for(int x=0;x<w;x++) {
            const float t=use.row(y)[x];
            uint8_t* p=tile.at(x,y);
            for(int c=0;c<3;c++) {
                // Dark leaves stay dark, never plain black. The least is a part of what the photo has
                // here, not of the tile: a tile that is too bright must still come down all the way.
                const float o=own[c].row(y)[x],s=shift[c].row(y)[x],l=std::max(level[c].row(y)[x],1.f);
                p[c]=toByte(wanted[c].row(y)[x]*(1-t)+std::max(o+s,o*.6f*std::clamp((l+s)/l,0.f,1.f))*t);
            }
        }
    });
    // Glow, flares and lights that ran into plain white look different in a zoomed view, and would leave
    // dark or bright rims around lamps. So whatever is wider than a few pixels of the photo is the
    // photo's, and only finer detail is the tile's.
    for(int c=0;c<3;c++) {
        Plane off(w,h);
        for(int y=0;y<h;y++) for(int x=0;x<w;x++) off.row(y)[x]=wanted[c].row(y)[x]-float(tile.at(x,y)[c]);
        off=blur(off,1.5f*k);
        rows(h,[&](int y) {for(int x=0;x<w;x++) {uint8_t& p=tile.at(x,y)[c];const float o=float(p);p=toByte(std::max(o+off.row(y)[x],o*.6f));}});
    }
    double all=0;for(auto u:used) all+=u;
    return {told?float(score/double(told)):0,float(double(told)*7/double(oo.v.size())),float(all/double(oo.v.size())),gains};
}
// How much sharper a picture is than another of the same view, from -1 to 1, by comparing the fine
// detail block by block. Blocks without detail do not count.
inline float sharper(const Image& a,const Image& b) {
    if(a.w!=b.w||a.h!=b.h||a.w<64||a.h<64) return 0;
    constexpr int size=32;
    float sum=0;int n=0;
    for(int y0=0;y0+size<a.h;y0+=size) for(int x0=0;x0+size<a.w;x0+=size) {
        float detail[2]{};
        const Image* both[]={&a,&b};
        for(int i=0;i<2;i++) for(int y=y0;y<y0+size;y+=2) for(int x=x0;x<x0+size;x++) {
            const uint8_t *p=both[i]->at(x,y),*right=both[i]->at(x+1,y),*down=both[i]->at(x,y+1);
            detail[i]+=float(std::abs(p[1]-right[1])+std::abs(p[1]-down[1]));
        }
        constexpr float floor=size*size/2;                      // half a step per pixel: nothing to see
        if(std::max(detail[0],detail[1])<2*floor) continue;
        sum+=std::clamp(std::log((detail[0]+floor)/(detail[1]+floor)),-1.f,1.f);n++;
    }
    return n<8?0:sum/float(n);
}
// Puts settled tiles together. Parts no tile covers come from the plain photo.
inline Image join(const std::vector<Image>& tiles,const Image& photo,const std::vector<Aim>& where,float tanX,float tanY,int scale,std::atomic<int>* rowsDone=nullptr) {
    Image out;out.size(photo.w*scale,photo.h*scale);
    std::vector<Basis> bases;
    for(auto a:where) bases.push_back(aimed(a,tanX,tanY));
    const float zx=float(scale)/tanX,zy=float(scale)/tanY;
    rows(out.h,[&](int y) {
        const float py=1-2*(float(y)+.5f)/float(out.h);
        for(int x=0;x<out.w;x++) {
            const float px=2*(float(x)+.5f)/float(out.w)-1;
            const V3 d{px*tanX,1,py*tanY};
            float sum[3]{},total=0;
            for(size_t i=0;i<tiles.size();i++) {
                if(std::fabs(px-where[i].x)*float(scale)>2||std::fabs(py-where[i].y)*float(scale)>2) continue;
                const float depth=dot(d,bases[i].front);
                const float u=dot(d,bases[i].right)/depth*zx,v=dot(d,bases[i].up)/depth*zy;
                const float ex=1-std::fabs(u),ey=1-std::fabs(v);
                if(ex<=.01f||ey<=.01f) continue;
                float weight=std::min(ex,ey);weight*=weight;weight*=weight;
                float rgb[3];
                sample(tiles[i],(u+1)*.5f*float(tiles[i].w)-.5f,(1-v)*.5f*float(tiles[i].h)-.5f,rgb);
                for(int c=0;c<3;c++) sum[c]+=rgb[c]*weight;
                total+=weight;
            }
            if(total<=0) {sample(photo,(float(x)+.5f)/float(scale)-.5f,(float(y)+.5f)/float(scale)-.5f,sum);total=1;}
            uint8_t* p=out.at(x,y);
            for(int c=0;c<3;c++) p[c]=toByte(sum[c]/total);
            p[3]=255;
        }
        if(rowsDone) ++*rowsDone;
    });
    return out;
}
}
