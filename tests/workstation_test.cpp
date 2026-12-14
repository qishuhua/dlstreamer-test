#include "workstation/metadata.hpp"
#include "workstation/service.hpp"
#include <iostream>
#include <stdexcept>

namespace ws=workstation;
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
static ws::Stamp t(ws::Ms ms){return {ms,1700000000000LL+ms};}
static const ws::Box person{.1,.1,.3,.6,.9,1};
static const ws::Box phone{.22,.4,.04,.06,.9};
static ws::Config cfg(){
    ws::Config c;
    c.seats={{"A01",{{.05,.05},{.46,.05},{.46,.95},{.05,.95}}},
             {"A02",{{.54,.05},{.95,.05},{.95,.95},{.54,.95}}}};
    return c;
}
static void lifecycle(){
    ws::Engine e(cfg());
    check(e.view()[0].presence=="unknown","initial unknown");
    for(int i=0;i<=2;++i) check(e.update({person},{},t(i*1000)).empty(),"occupied is not synthetic return");
    check(e.view()[0].presence=="occupied"&&e.view()[1].presence=="vacant","seat-specific occupancy");
    check(e.update({},{},t(3000)).empty(),"initial gap");
    check(e.update({person},{},t(4000)).empty(),"short occlusion cleared");
    for(int i=5;i<10;++i)check(e.update({},{},t(i*1000)).empty(),"no early away");
    auto started=e.update({},{},t(10000));
    check(started.size()==1&&started[0].type=="away"&&started[0].status=="active"&&started[0].start==t(5000).wall,"away threshold and start");
    check(e.view()[0].away_ms==5000,"away duration");
    auto different=person;different.track=9;
    check(e.update({different},{},t(11000)).empty(),"not instant return");
    check(e.update({different},{},t(12000)).empty(),"still confirming");
    auto close=e.update({different},{},t(13000));
    check(close.size()==1&&close[0].duration==6000&&close[0].status=="closed","new track can confirm a return");
}
static void loss_and_ambiguity(){
    ws::Engine e(cfg());
    for(int i=0;i<=2;++i)e.update({person},{},t(i*1000));
    for(int i=3;i<=8;++i)e.update({},{},t(i*1000));
    const auto ended=e.interrupt();
    check(ended.size()==1&&ended[0].status=="interrupted"&&ended[0].end==t(8000).wall&&ended[0].duration==5000,"end on last valid frame");
    check(e.view()[0].presence=="unknown","disconnect must never create a vacant decision");
    check(e.update({},{},t(33000)).empty()&&e.view()[0].presence=="vacant","no extended absence after reconnect");
    auto c=cfg();c.seats[1].polygon=c.seats[0].polygon;
    ws::Engine ambiguous(c);
    check(ambiguous.update({person},{},t(0)).empty()&&ambiguous.view()[0].presence=="unknown"&&ambiguous.view()[1].presence=="unknown","overlap cannot assign a person to two seats");
    ws::Engine gap(cfg());
    for(int i=0;i<=2;++i)gap.update({person},{},t(i*1000));
    gap.update({},{},t(3000));
    check(gap.update({},{},t(9000)).empty()&&gap.view()[0].presence=="vacant","sampling gap resets leave confirmation");
}
static void phones(){
    ws::Engine e(cfg());
    for(int i=0;i<=2;++i)e.update({person},{},t(i*1000));
    auto desk=phone;desk.x=.42;
    for(int i=3;i<=6;++i)check(e.update({person},{desk},t(i*1000)).empty(),"desk phone must not produce a phone-use event");
    check(e.view()[0].phone=="detected","visible phone without person association");
    for(int i=7;i<10;++i)check(e.update({person},{phone},t(i*1000)).empty(),"phone threshold");
    auto ev=e.update({person},{phone},t(10000));
    check(ev.size()==1&&ev[0].type=="suspected_phone_use"&&e.view()[0].phone=="suspected_use","sustained phone candidate");
    auto another=person;another.track=9;
    auto ended=e.update({another},{phone},t(11000));
    check(ended.size()==1&&ended[0].status=="interrupted"&&e.view()[0].phone=="near_person","no inherited phone event when track changes");
}
static void metadata(){
    const auto empty=ws::parse_detections(ws::json::parse(R"({"resolution":{"width":640,"height":480}})"),640,480);
    check(empty&&empty->people.empty(),"genuine zero detections");
    check(!ws::parse_detections(ws::json::object(),640,480),"invalid metadata is not a vacant frame");
    auto j=ws::json::parse(R"({"objects":[
      {"x":64,"y":48,"w":192,"h":288,"detection":{"label":"person","confidence":0.9}},
      {"detection":{"bounding_box":{"x_min":0.2,"y_min":0.4,"x_max":0.27,"y_max":0.5},"label":"cell phone","confidence":0.8}},
      {"x":100,"y":100,"w":5,"h":5,"detection":{"label":"chair","confidence":0.9}}]})");
    const auto d=ws::parse_detections(j,640,480);
    check(d&&d->people.size()==1&&d->phones.size()==1&&std::abs(d->people[0].x-.1)<.0001,"person/phone extraction and normalization");
}
static void storage(){
    ws::Db db(":memory:");
    const auto config=cfg();
    db.save("camera-a",config,"rtsp://dummy:secret@camera.invalid/stream");
    ws::Config copy;std::string url;
    check(db.load("camera-a",copy,url)&&copy.seats.size()==2&&url.find("secret")!=std::string::npos,"config round trip");
    check(!db.load("camera-b",copy,url),"camera isolation");
    db.events("camera-a",{{"A01","away","active",1000,0,0}});
    db.events("camera-a",{{"A01","away","closed",1000,3500,2500},{"A02","away","active",4000,0,0}});
    db.recover("camera-a");
    auto recent=db.recent("camera-a");
    check(recent.size()==2&&recent[0]["status"]=="interrupted"&&recent[0]["duration"]==0&&recent[1]["duration"]==2500,"upsert and restart recovery");
    db.prune("camera-a",3000);
    check(db.recent("camera-a").size()==1&&db.recent("camera-b").empty(),"retention and camera isolation");
    auto invalid=ws::config_json(config);invalid["seats"][0]["polygon"]={{0,0},{1,1},{1,0},{0,1}};
    try{ws::parse_config(invalid);throw std::runtime_error("accepted a self-intersecting polygon");}catch(const std::invalid_argument&){}
}
int main(){
 try{lifecycle();loss_and_ambiguity();phones();metadata();storage();}
 catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
