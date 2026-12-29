// An invented scene that is only a function of the view direction, for the photo tests.
#pragma once
#include "hires.h"
namespace testScene {
using namespace hires;
// A sine good to 0.001. The library's is so slow with some compilers that the pretend game drops
// below three frames a second, and the plugin takes Photo Mode for closed.
inline float wave(float x) {
    x*=.15915494f;x-=std::floor(x+.5f);                               // turns, -0.5 to 0.5
    const float y=8*x-16*x*std::fabs(x);
    return y*(.775f+.225f*std::fabs(y));
}
// Fine lines, letters-like blocks and smooth shading, as a function of direction only.
inline void scene(V3 d,float (&c)[3]) {
    const float a=d.x/d.y,e=d.z/d.y;
    auto hash=[](int x,int y){uint32_t n=uint32_t(x)*374761393u+uint32_t(y)*668265263u;n=(n^(n>>13))*1274126177u;return float((n^(n>>16))&255)/255;};
    const float blocks=hash(int(std::floor(a*260)),int(std::floor(e*260))),coarse=hash(int(std::floor(a*30)),int(std::floor(e*30)));
    const float line=std::fabs(wave(a*500+e*210))<.25f?0.f:1.f;
    const float ground=e<-.12f?.55f:1;
    c[0]=(60+90*coarse+70*blocks*line)*ground;c[1]=(50+60*coarse+100*blocks)*ground;c[2]=(70+50*wave(a*9)+80*blocks*line)*ground;
}
inline Image shoot(const Basis& b,float tanX,float tanY,int w,int h,float gain,float vignette,float soft,float pixel=1) {
    Image out;out.size(w,h);
    rows(h,[&](int y){for(int x=0;x<w;x++) {
        float sum[3]{};
        const float u0=2*(float(x)+.5f)/float(w)-1,v0=1-2*(float(y)+.5f)/float(h);
        // Pixels are averages over their own area. The far left is out of focus: a wider average.
        const V3 mid{b.front.x+b.right.x*u0*tanX+b.up.x*v0*tanY,b.front.y+b.right.y*u0*tanX+b.up.y*v0*tanY,b.front.z+b.right.z*u0*tanX+b.up.z*v0*tanY};
        const float spread=soft>0&&mid.x/mid.y<-.35f?soft:pixel;const int n=spread>1?12:4;
        for(int j=0;j<n;j++) for(int i=0;i<n;i++) {
            const float u=(u0+2*spread*((float(i)+.5f)/float(n)-.5f)/float(w))*tanX,v=(v0+2*spread*((float(j)+.5f)/float(n)-.5f)/float(h))*tanY;
            float c[3];scene({b.front.x+b.right.x*u+b.up.x*v,b.front.y+b.right.y*u+b.up.y*v,b.front.z+b.right.z*u+b.up.z*v},c);
            for(int k=0;k<3;k++) sum[k]+=c[k];
        }
        const float shade=gain*(1-vignette*(u0*u0+v0*v0)/2)/float(n*n);
        for(int k=0;k<3;k++) out.at(x,y)[k]=toByte(sum[k]*shade);
    }});
    return out;
}
// Mean error over a part of the picture, 0 to 255.
inline double error(const Image& a,const Image& b,float x0,float x1) {
    double sum=0;size_t n=0;
    for(int y=0;y<a.h;y+=2) for(int x=int(float(a.w)*x0);x<int(float(a.w)*x1);x+=2) {for(int c=0;c<3;c++) sum+=std::abs(a.at(x,y)[c]-b.at(x,y)[c]);n+=3;}
    return sum/double(n);
}
}
