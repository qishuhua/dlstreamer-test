#pragma once
#include "engine.hpp"
#include "BYTETracker.h"

namespace workstation {
inline double overlap(Box a,Box b){
    const auto w=std::max(0.,std::min(a.x+a.w,b.x+b.w)-std::max(a.x,b.x));
    const auto h=std::max(0.,std::min(a.y+a.h,b.y+b.h)-std::max(a.y,b.y));
    return w*h/(a.w*a.h+b.w*b.h-w*h);
}
inline std::vector<Box> track_people(BYTETracker& tracker,const std::vector<Box>& raw){
    // ByteTrack works in pixel-like units; coordinates are still normalized at the service boundary.
    constexpr double scale=1000;
    std::vector<Object> boxes;
    for(const auto& b:raw) boxes.push_back({cv::Rect_<float>(b.x*scale,b.y*scale,b.w*scale,b.h*scale),0,static_cast<float>(b.score)});
    std::vector<Box> result;
    for(const auto& t:tracker.update(boxes)){
        Box b{t.tlwh[0]/scale,t.tlwh[1]/scale,t.tlwh[2]/scale,t.tlwh[3]/scale,t.score,t.track_id};
        if(good_box(b)) result.push_back(b);
    }
    // A confident, not-yet-confirmed track inhibits a vacant decision without
    // forcing the detection into a seat or exposing a fabricated track ID.
    const auto tracked=result.size();
    for(const auto& b:raw) if(b.score>=.5&&std::none_of(result.begin(),result.begin()+tracked,[&](auto t){return overlap(t,b)>.5;})) result.push_back(b);
    return result;
}
}
