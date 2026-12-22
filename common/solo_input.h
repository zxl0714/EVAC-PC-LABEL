#pragma once
#include <array>
#include <cstdint>
namespace cave {
// Edges, not held buttons, transfer control. A stick must first return near
// neutral to re-arm, so a resting or drifting device cannot steal 1P.
struct SoloInput {
    std::array<unsigned,2> previous{};
    unsigned primary{};
    void Sample(unsigned i,bool connected,unsigned buttons,int x,int y,int rx,int ry,int lt,int rt) {
        if(!connected){previous[i]=0;return;}
        unsigned now=buttons;
        const auto axis=[&](int value,unsigned bit,int low,int high) {
            const int threshold=(previous[i]&(1u<<bit))?low:high;
            if(value>threshold)now|=1u<<bit;
        };
        unsigned bit=21;
        for(int v:{x,y,rx,ry}){
            axis(v,bit++,6000,16500);
            axis(-v,bit++,6000,16500);
        }
        axis(lt,29,30,100);axis(rt,30,30,100);
        if(now&~previous[i])primary=i;
        previous[i]=now;
    }
};
constexpr unsigned ShiftMask(unsigned id,bool xbox) {
    constexpr unsigned x[]{0,64,128,256,512},p[]{0,2,4,1024,2048};
    return id<5?(xbox?x[id]:p[id]):0;
}
template<class Axis> inline void ShiftDirections(unsigned buttons,bool xbox,Axis neutral,Axis low,Axis high,
                                               Axis& lx,Axis& ly,Axis& rx,Axis& ry) {
    const unsigned up=xbox?1:16,down=xbox?2:64,left=xbox?4:128,right=xbox?8:32;
    if(buttons&(left|right))rx=(buttons&left)?low:high;
    else if(lx!=neutral)rx=lx;
    if(buttons&(up|down))ry=((buttons&up)!=0)==xbox?high:low;
    else if(ly!=neutral)ry=ly;
    lx=ly=neutral;
}
}
