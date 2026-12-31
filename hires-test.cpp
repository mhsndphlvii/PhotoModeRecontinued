// Photographs an invented scene in tiles and compares the result with the same scene drawn at
// full resolution. The tiles get what a game adds: other brightness and vignette. The photo has lens blur too.
#include "test-scene.h"
#include <chrono>
#include <cstdio>
#undef NDEBUG
#include <cassert>
using namespace testScene;
int main() {
    setvbuf(stdout,nullptr,_IONBF,0);
    for(float fov:{50.f,75.f}) for(int scale:{2,4}) {
        const int w=960,h=540;const float tanY=std::tan(fov*3.14159265f/360),tanX=tanY*16/9;
        const float zoomTan=std::tan(zoomed(fov,scale)*3.14159265f/360);assert(std::fabs(zoomTan*float(scale)-tanY)<1e-4f);
        const Image truth=shoot({},tanX,tanY,w*scale,h*scale,1,.3f,float(8*scale)),photo=shoot({},tanX,tanY,w,h,1,.3f,8);
        const auto where=aims(scale);std::vector<Image> tiles;
        for(size_t i=0;i<where.size();i++)                                  // without lens blur, as the plugin takes them
            tiles.push_back(shoot(aimed(where[i],tanX,tanY),tanX/float(scale),tanY/float(scale),w,h,i%2?1.15f:.9f,.3f,0));
        std::vector<Image> plain;                                            // the best tiles can do: nothing added by the game
        for(auto a:where) plain.push_back(shoot(aimed(a,tanX,tanY),tanX/float(scale),tanY/float(scale),w,h,1,0,0));
        const Image bare=shoot({},tanX,tanY,w*scale,h*scale,1,0,0);
        const double best=error(join(plain,photo,where,tanX,tanY,scale),bare,0,1);
        const auto from=std::chrono::steady_clock::now();
        float worst=1,score=0;
        for(size_t i=0;i<tiles.size();i++) {const auto m=settle(tiles[i],photo,where[i],tanX,tanY,scale);worst=std::min(worst,m.score);score+=m.score;}
        const Image made=join(tiles,photo,where,tanX,tanY,scale);
        const double took=std::chrono::duration<double>(std::chrono::steady_clock::now()-from).count();
        const Image stretched=join({},photo,{},tanX,tanY,scale);
        const float split=.5f+.5f*-.35f/tanX;                                // out of focus left of here
        const double e=error(made,truth,split+.03f,1),s=error(stretched,truth,split+.03f,1),be=error(made,truth,0,split-.03f),bs=error(stretched,truth,0,split-.03f);
        printf("fov %.0f, %dx: error %.2f (stretched photo %.2f), blurred part %.2f (%.2f), worst match %.2f, %.1f s, unavoidable %.2f\n",fov,scale,e,s,be,bs,worst,took,best);
        assert(e<best+1.5 && e<s*.75 && be<bs+1.5 && score/float(tiles.size())>.5f);
        // Tiles from somewhere else must be noticed, and must not reach the picture.
        auto wrong=shoot(aimed({.9f,.9f},tanX,tanY),tanX/float(scale),tanY/float(scale),w,h,1,0,8);
        const auto bad=settle(wrong,photo,where[0],tanX,tanY,scale);
        printf("  wrong tile: match %.2f\n",bad.score);assert(bad.score<.3f);
    }
    {   // Tiles without lens blur: a part the photo shows a little soft gets their detail, a blurred one stays blurred.
        const int w=640,h=360,scale=2;const float tanY=std::tan(50*3.14159265f/360),tanX=tanY*16/9;const Aim aim{-.5f,.3f};
        const auto part=[&](float soft){return shoot(aimed(aim,tanX,tanY),tanX/scale,tanY/scale,w,h,1,0,soft);};
        const Image clear=part(0),visible=part(8*scale);
        Image a=clear,b=clear;const float inside=.2f,split=.5f;                         // the soft area, without the strip beyond the photo
        settle(a,shoot({},tanX,tanY,w,h,1,0,3),aim,tanX,tanY,scale);settle(b,shoot({},tanX,tanY,w,h,1,0,8),aim,tanX,tanY,scale);
        printf("a little soft: %.2f from clear; blurred: %.2f from blurred, %.2f from clear\n",error(a,clear,inside,split),error(b,visible,inside,split),error(b,clear,inside,split));
        assert(error(a,clear,inside,split)<4 && error(b,visible,inside,split)<3 && error(b,clear,inside,split)>8);
        const float more=sharper(clear,part(4)),less=sharper(part(4),clear),same=sharper(clear,clear);
        printf("sharper: %.2f, %.2f, %.2f\n",more,less,same);assert(more>.05f&&less<-.05f&&same==0);
    }
    // The game sets its exposure anew for a zoomed view: the tiles are much brighter or darker than the
    // photo. The result must look like the photo all the same, and what is blurred must stay blurred.
    for(float gain:{.5f,1.5f,2.2f}) {
        const int w=960,h=540,scale=2;const float tanY=std::tan(50*3.14159265f/360),tanX=tanY*16/9;
        constexpr float dusk=.4f;                                       // dark enough that no tile runs into plain white
        const Image truth=shoot({},tanX,tanY,w*scale,h*scale,dusk,.3f,float(8*scale)),photo=shoot({},tanX,tanY,w,h,dusk,.3f,8);
        const auto where=aims(scale);std::vector<Image> tiles;
        for(auto a:where) {tiles.push_back(shoot(aimed(a,tanX,tanY),tanX/scale,tanY/scale,w,h,dusk*gain,.3f,0));settle(tiles.back(),photo,a,tanX,tanY,scale);}
        const Image made=join(tiles,photo,where,tanX,tanY,scale);
        const float split=.5f+.5f*-.35f/tanX;
        const double sharp=error(made,truth,split+.03f,1),soft=error(made,truth,0,split-.03f);
        printf("tiles %.1f times as bright: error %.2f, blurred part %.2f\n",gain,sharp,soft);
        assert(sharp<2 && soft<1.5);
    }
    {   // A lamp at night: its glow has a fixed size on the screen, so it covers less of the scene in a zoomed
        // view, and it runs into plain white. Neither may leave a rim around the lamp.
        const int w=960,h=540,scale=2;const float tanY=std::tan(50*3.14159265f/360),tanX=tanY*16/9;
        const auto lamp=[](Image im,const Basis& b,float tx,float ty,float gain) {
            const V3 d{.1f,1,.05f};const float depth=dot(d,b.front);
            const float cx=(dot(d,b.right)/depth/tx+1)*.5f*float(im.w),cy=(1-dot(d,b.up)/depth/ty)*.5f*float(im.h);
            for(int y=0;y<im.h;y++) for(int x=0;x<im.w;x++) {
                const float r=std::hypot(float(x)-cx,float(y)-cy),light=gain*(r<8?400.f:180*std::exp(-(r-8)/14));
                for(int c=0;c<3;c++) im.at(x,y)[c]=toByte(float(im.at(x,y)[c])+light);
            }
            return im;
        };
        const Image photo=lamp(shoot({},tanX,tanY,w,h,.2f,0,0),{},tanX,tanY,1);
        const auto where=aims(scale);std::vector<Image> tiles;
        for(auto a:where) {
            const Basis b=aimed(a,tanX,tanY);
            tiles.push_back(lamp(shoot(b,tanX/scale,tanY/scale,w,h,.34f,0,0),b,tanX/scale,tanY/scale,1.7f));
            settle(tiles.back(),photo,a,tanX,tanY,scale);
        }
        const Image made=join(tiles,photo,where,tanX,tanY,scale);
        Plane off(w,h);
        for(int y=0;y<h;y++) for(int x=0;x<w;x++) for(int j=0;j<2;j++) for(int i=0;i<2;i++) off.row(y)[x]+=(float(made.at(2*x+i,2*y+j)[1])-float(photo.at(x,y)[1]))/4;
        off=blur(off,2.5f);
        float most=0;for(float v:off.v) most=std::max(most,std::fabs(v));
        printf("lamp at night: %.1f off at most\n",most);
        assert(most<6);
    }
    puts("High-resolution photo tests passed.");
}
