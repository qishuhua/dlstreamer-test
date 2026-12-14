#pragma once
#include "engine.hpp"
#include <nlohmann/json.hpp>

namespace workstation {
struct Detections { std::vector<Box> people, phones; };
inline std::optional<Detections> parse_detections(const nlohmann::json& j,int width,int height) {
    if(!j.is_object()||width<=0||height<=0) return std::nullopt;
    Detections d;
    const auto it=j.find("objects");
    if(it==j.end()) return j.contains("resolution")?std::optional<Detections>(d):std::nullopt;
    if(!it->is_array()||it->size()>4096) return std::nullopt;
    for(const auto& o:*it) {
        if(!o.is_object()) return std::nullopt;
        const auto& det=o.contains("detection")&&o["detection"].is_object()?o["detection"]:o;
        const int id=det.value("label_id",-1);
        auto label=det.value("label",std::string{});
        if(label.empty()) for(const char* key:{"label","region_type","object_type"})
            if(o.contains(key)&&o[key].is_string()){label=o[key].get<std::string>();break;}
        const bool person=label=="person"||(label.empty()&&id==0);
        const bool phone=label=="cell phone"||label=="cell_phone"||label=="mobile phone"||(label.empty()&&id==67);
        if(!person&&!phone) continue;
        Box b{};
        b.score=det.value("confidence",0.);
        if(o.contains("x")&&o.contains("y")&&o.contains("w")&&o.contains("h")){
            b.x=o.at("x").get<double>()/width;b.y=o.at("y").get<double>()/height;
            b.w=o.at("w").get<double>()/width;b.h=o.at("h").get<double>()/height;
        }else{
            const auto& box=det.at("bounding_box");
            b.x=box.at("x_min").get<double>();b.y=box.at("y_min").get<double>();
            b.w=box.at("x_max").get<double>()-b.x;b.h=box.at("y_max").get<double>()-b.y;
        }
        if(!good_box(b)||b.score<=0||b.score>1) continue;
        const double right=std::min(1.,b.x+b.w), bottom=std::min(1.,b.y+b.h);
        b.x=std::max(0.,b.x); b.y=std::max(0.,b.y); b.w=right-b.x; b.h=bottom-b.y;
        if(!good_box(b)) continue;
        if(person&&b.score>=.12) d.people.push_back(b);
        if(phone&&b.score>=.45) d.phones.push_back(b);
    }
    const auto cap=[](std::vector<Box>& boxes){
        std::stable_sort(boxes.begin(),boxes.end(),[](auto& a,auto& b){return a.score>b.score;});
        if(boxes.size()>256) boxes.resize(256);
    };
    cap(d.people);cap(d.phones);
    return d;
}
}
