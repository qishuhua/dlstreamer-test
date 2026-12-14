#include "workstation/tracking.hpp"
#include <iostream>

int main(){
    BYTETracker tracker(5,30);
    const workstation::Box high{.2,.15,.30,.55,.91};
    auto result=workstation::track_people(tracker,{high});
    if(result.size()!=1||result[0].track<=0) return 1;
    const auto id=result[0].track;
    auto low=high;low.x+=.01;low.score=.35;
    result=workstation::track_people(tracker,{low});
    if(result.size()!=1||result[0].track!=id) {
        std::cerr<<"ByteTrack failed to retain the track across a low-score frame\n";return 1;
    }
    if(!workstation::track_people(tracker,{}).empty()) return 1;
    result=workstation::track_people(tracker,{high});
    if(result.size()!=1||result[0].track!=id) {
        std::cerr<<"ByteTrack failed to recover the track after a short gap\n";return 1;
    }
}
