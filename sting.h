// The short guitar flourish for a finished photo. An original few notes, made from plucked-string
// arithmetic when it is first needed: no recording, and nothing taken from the game.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace sting {
constexpr int rate=44100;
// One plucked string (Karplus-Strong). The pitch slides up by `bend` half steps and then trembles.
inline void pluck(std::vector<float>& out,float at,float length,float pitch,float loud,float bend=0,float dull=.38f,float keep=.9985f) {
    std::vector<float> line(2048);
    uint32_t seed=uint32_t(pitch*977)|1;float soft=0;
    const float period=rate/pitch;
    for(int i=0;i<2048;i++) {seed=seed*1664525u+1013904223u;soft+=.55f*((float(seed>>16)/32768.f-1)-soft);line[size_t(i)]=i<int(period)+2?soft:0;}
    size_t w=size_t(period)+2;float last=0;
    const int from=int(at*rate),n=int(length*rate);
    for(int i=0;i<n && size_t(from+i)<out.size();i++) {
        const float t=float(i)/rate,slide=std::clamp((t-.10f)/.16f,0.f,1.f);
        const float tremble=bend?.22f*std::sin(6.28318f*5.6f*t)*std::clamp((t-.45f)/.5f,0.f,1.f):0;
        const float back=rate/(pitch*std::exp2((bend*slide*slide*(3-2*slide)+tremble)/12));
        const float pos=float(w)+2048-back+dull;const size_t k=size_t(pos);const float f=pos-float(k);
        const float v=line[k&2047]*(1-f)+line[(k+1)&2047]*f;
        const float kept=(v*(1-dull)+last*dull)*keep;last=v;
        line[w&2047]=kept;w=(w&2047)+1;
        const float end=std::min(1.f,float(n-i)/(.03f*rate));
        out[size_t(from+i)]+=v*loud*end;
    }
}
// A complete WAV file in memory.
inline std::vector<uint8_t> make() {
    const size_t n=size_t(rate*3.4f);
    std::vector<float> chords(n),lead(n),mix(n);
    auto power=[&](float at,float length,float root,float loud) {for(float r:{1.f,1.4983f,2.f}) pluck(chords,at,length,root*r,loud);};
    power(0,.15f,82.41f,.9f);power(.19f,.13f,98.f,.9f);power(.36f,.13f,110.f,.9f);power(.55f,2.7f,82.41f,1.f);
    pluck(lead,.19f,.16f,392.f,.9f,0,.12f,.9996f);pluck(lead,.36f,.18f,440.f,.9f,0,.12f,.9996f);pluck(lead,.55f,2.6f,587.33f,1.f,2,.1f,.9998f);   // D bent up to E
    // An amplifier: overdrive, then a speaker that lets neither rumble nor fizz through.
    float low1=0,low2=0,rumble=0;
    for(size_t i=0;i<n;i++) {
        const float t=float(i)/rate;
        float v=std::tanh(chords[i]*5.f)*.4f+std::tanh(lead[i]*45.f)*.5f;
        for(float hit:{0.f,.19f,.36f,.55f}) if(t>=hit) {              // a drum under each chord
            const float a=t-hit;if(a<.35f) v+=.55f*std::sin(6.28318f*(48*a+3.2f*(1-std::exp(-a*28))))*std::exp(-a*11);
        }
        low1+=.42f*(v-low1);low2+=.42f*(low1-low2);rumble+=.006f*(low2-rumble);
        mix[i]=low2-rumble;
    }
    for(const auto& [delay,much]:{std::pair{.043f,.22f},{.071f,.2f},{.113f,.17f},{.187f,.13f}})             // a room
        for(size_t d=size_t(delay*rate),i=d;i<n;i++) mix[i]+=mix[i-d]*much;
    float most=.001f;for(float v:mix) most=std::max(most,std::fabs(v));
    std::vector<uint8_t> file(44+n*2);
    auto put=[&](size_t at,const void* from,size_t size){memcpy(&file[at],from,size);};
    const uint32_t data=uint32_t(n*2),riff=36+data,sixteen=16,hz=rate,bytes=rate*2;const uint16_t one=1,two=2,bits=16;
    put(0,"RIFF",4);put(4,&riff,4);put(8,"WAVEfmt ",8);put(16,&sixteen,4);put(20,&one,2);put(22,&one,2);put(24,&hz,4);put(28,&bytes,4);
    put(32,&two,2);put(34,&bits,2);put(36,"data",4);put(40,&data,4);
    for(size_t i=0;i<n;i++) {
        const float t=float(i)/float(n),fade=t<.6f?1:(1-t)/.4f;
        const auto v=int16_t(std::lround(mix[i]/most*.55f*fade*32767));put(44+i*2,&v,2);
    }
    return file;
}
}
