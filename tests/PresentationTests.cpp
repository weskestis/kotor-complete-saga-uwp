// SPDX-License-Identifier: GPL-3.0-or-later
#include "Presentation.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <iostream>
#include <vector>
using namespace kotor::video;
int main() {
    GraphicsSettings s;
    for(const auto& mode:standardResolutions()) {
        s.renderWidth=mode.width; s.renderHeight=mode.height;
        for(int scale=50;scale<=100;scale+=5) {
            s.resolutionScale=scale;
            const auto out=presentationSize(s);
            assert(out.width>=1920 && out.height>=1080);
            assert(out.width*9==out.height*16);
            assert(out.width==(mode.width<1920?1920u:unsigned(mode.width)));
        }
    }
    s.renderWidth=8; s.renderHeight=8;
    assert(presentationSize(s)==fullHD);
    s.renderWidth=3840; s.renderHeight=360;
    assert(presentationSize(s)==fullHD);
    constexpr OutputSize tiny{8,8}, uhd{3840,2160}, none{0,0};
    int tries=0;
    auto actual=acquireOutput(fullHD,false,[&](OutputSize size,bool resize) {
        assert(size==fullHD && resize==(tries>0));
        return ++tries==1?tiny:fullHD;
    });
    assert(actual==fullHD && tries==2);
    std::vector<OutputSize> history;
    actual=acquireOutput(uhd,true,[&](OutputSize size,bool resize){
        assert(resize);history.push_back(size);
        return size==uhd?none:size;
    });
    assert(actual==fullHD && history.size()==2 && history[0]==uhd && history[1]==fullHD);
    actual=acquireOutput(fullHD,true,[&](OutputSize size,bool resize){
        assert(resize); return size==fallbackHD?size:tiny;
    });
    assert(actual==fallbackHD);
    tries=0;
    actual=acquireOutput(uhd,true,[&](OutputSize size,bool resize) {
        assert(resize && size.width>=1280 && size.height>=720);
        ++tries;return tiny;
    });
    assert(actual==none && tries==3);
    assert(acquireOutput(uhd,true,[](OutputSize size,bool){return size;})==uhd);
    std::cout<<"Explicit Xbox sizing, 8x8 recovery, scale independence and bounded fallback passed\n";
}
