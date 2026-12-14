#pragma once
#include "engine.hpp"
#include <sqlite3.h>
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <set>

namespace workstation {
using json = nlohmann::json;
inline Stamp now() {
    using namespace std::chrono;
    return {duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count(),
            duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count()};
}
inline std::string env(const char* key,const char* fallback="") {
    const auto* p=std::getenv(key); return p&&*p?p:fallback;
}
inline bool valid_id(const std::string& s) {
    if(s.empty()||s.size()>48) return false;
    for(unsigned char c:s) if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-')) return false;
    return true;
}
inline void validate_rtsp(const std::string& url) {
    if(url.empty()) return; // an empty value explicitly disables the camera
    const size_t begin=url.rfind("rtsp://",0)==0?7:url.rfind("rtsps://",0)==0?8:0;
    if(!begin||url.size()<=begin||url[begin]=='/'||url.size()>2048||
        std::any_of(url.begin(),url.end(),[](unsigned char c){return c<=32||c==127;}))
        throw std::invalid_argument("请输入有效的 RTSP 或 RTSPS 地址");
}
inline Ms duration(const json& j,const char* key,Ms def) {
    if(!j.contains(key)) return def;
    const auto& val=j.at(key);
    if(!val.is_number_integer()) throw std::invalid_argument("阈值应为整数毫秒");
    const auto n=val.get<Ms>();
    if(n<500||n>600000) throw std::invalid_argument("阈值范围：500–600000 毫秒");
    return n;
}
inline Config parse_config(const json& j) {
    if(!j.is_object()||!j.contains("seats")||!j["seats"].is_array()||j["seats"].size()>64)
        throw std::invalid_argument("工位配置必须是数组，最多 64 个工位");
    Config c;
    c.leave_ms=duration(j,"leave_ms",c.leave_ms); c.return_ms=duration(j,"return_ms",c.return_ms);
    c.phone_ms=duration(j,"phone_ms",c.phone_ms); c.torso_anchor=j.value("torso_anchor",false);
    std::set<std::string> used;
    for(const auto& item:j["seats"]) {
        Seat s{item.at("id").get<std::string>(),{}};
        if(!valid_id(s.id)||!used.insert(s.id).second) throw std::invalid_argument("工位编号无效或重复");
        const auto& polygon=item.at("polygon");
        if(!polygon.is_array()||polygon.size()>24) throw std::invalid_argument("无效的多边形");
        for(const auto& p:polygon) {
            if(!p.is_array()||p.size()!=2) throw std::invalid_argument("无效的多边形坐标");
            s.polygon.push_back({p.at(0).get<double>(),p.at(1).get<double>()});
        }
        if(!valid_polygon(s.polygon)) throw std::invalid_argument("工位多边形无效或自交");
        c.seats.push_back(std::move(s));
    }
    return c;
}
inline json config_json(const Config& c) {
    json seats=json::array();
    for(const auto& s:c.seats) {
        json poly=json::array();
        for(auto p:s.polygon) poly.push_back({p.x,p.y});
        seats.push_back({{"id",s.id},{"polygon",poly}});
    }
    return {{"seats",seats},{"leave_ms",c.leave_ms},{"return_ms",c.return_ms},
            {"phone_ms",c.phone_ms},{"torso_anchor",c.torso_anchor}};
}
class Db {
    sqlite3* db_=nullptr;
    struct Statement {
        sqlite3_stmt* p=nullptr;
        Statement(sqlite3* d,const char* sql) {
            if(sqlite3_prepare_v2(d,sql,-1,&p,nullptr)!=SQLITE_OK) throw std::runtime_error("SQLite statement failed");
        }
        ~Statement(){ sqlite3_finalize(p); }
        void text(int i,const std::string& s) { if(sqlite3_bind_text(p,i,s.c_str(),-1,SQLITE_TRANSIENT)!=SQLITE_OK) throw std::runtime_error("SQLite bind failed"); }
        void integer(int i,Ms n) { if(sqlite3_bind_int64(p,i,n)!=SQLITE_OK) throw std::runtime_error("SQLite bind failed"); }
        std::string text_col(int i) { const auto* s=sqlite3_column_text(p,i); return s?reinterpret_cast<const char*>(s):""; }
        int step(){ auto r=sqlite3_step(p); if(r!=SQLITE_ROW&&r!=SQLITE_DONE) throw std::runtime_error("SQLite write/read failed"); return r; }
    };
    void exec(const char* sql){ if(sqlite3_exec(db_,sql,nullptr,nullptr,nullptr)!=SQLITE_OK) throw std::runtime_error("SQLite operation failed"); }
public:
    explicit Db(const std::string& file){
        if(sqlite3_open(file.c_str(),&db_)!=SQLITE_OK){ sqlite3_close(db_); throw std::runtime_error("无法打开工位数据库"); }
        try {
            sqlite3_busy_timeout(db_,2500);
            exec("PRAGMA journal_mode=WAL; CREATE TABLE IF NOT EXISTS workstation_config(camera TEXT PRIMARY KEY,config TEXT NOT NULL,rtsp TEXT NOT NULL);"
                 "CREATE TABLE IF NOT EXISTS workstation_events(camera TEXT NOT NULL,seat TEXT NOT NULL,type TEXT NOT NULL,"
                 "start INTEGER NOT NULL,end INTEGER NOT NULL,duration INTEGER NOT NULL,status TEXT NOT NULL,PRIMARY KEY(camera,seat,type,start));"
                 "CREATE INDEX IF NOT EXISTS workstation_events_recent ON workstation_events(camera,start DESC);");
        } catch(...) {sqlite3_close(db_); throw;}
    }
    ~Db(){sqlite3_close(db_);}
    Db(const Db&)=delete;
    Db& operator=(const Db&)=delete;
    void recover(const std::string& camera){
        Statement q(db_,"UPDATE workstation_events SET status='interrupted',end=start WHERE camera=? AND status='active'");
        q.text(1,camera); q.step();
    }
    bool load(const std::string& camera,Config& c,std::string& url){
        Statement q(db_,"SELECT config,rtsp FROM workstation_config WHERE camera=?"); q.text(1,camera);
        if(q.step()!=SQLITE_ROW) return false;
        c=parse_config(json::parse(q.text_col(0))); url=q.text_col(1); validate_rtsp(url); return true;
    }
    void save(const std::string& camera,const Config& c,const std::string& url){
        Statement q(db_,"INSERT INTO workstation_config(camera,config,rtsp) VALUES(?,?,?) ON CONFLICT(camera) DO UPDATE SET config=excluded.config,rtsp=excluded.rtsp");
        q.text(1,camera); q.text(2,config_json(c).dump()); q.text(3,url); q.step();
    }
    void events(const std::string& camera,const std::vector<Event>& events){
        if(events.empty()) return;
        exec("BEGIN");
        try{
            for(const auto& e:events){
                Statement q(db_,"INSERT INTO workstation_events(camera,seat,type,start,end,duration,status) VALUES(?,?,?,?,?,?,?) "
                                "ON CONFLICT(camera,seat,type,start) DO UPDATE SET end=excluded.end,duration=excluded.duration,status=excluded.status");
                q.text(1,camera);q.text(2,e.seat);q.text(3,e.type);q.integer(4,e.start);q.integer(5,e.end);q.integer(6,e.duration);q.text(7,e.status);q.step();
            }
            exec("COMMIT");
        }catch(...){sqlite3_exec(db_,"ROLLBACK",nullptr,nullptr,nullptr);throw;}
    }
    void prune(const std::string& camera,Ms limit){
        Statement q(db_,"DELETE FROM workstation_events WHERE camera=? AND start<? AND status<>'active'");
        q.text(1,camera);q.integer(2,limit);q.step();
    }
    json recent(const std::string& camera){
        Statement q(db_,"SELECT seat,type,start,end,duration,status FROM workstation_events WHERE camera=? ORDER BY start DESC,seat LIMIT 200");
        q.text(1,camera);
        auto rows=json::array();
        while(q.step()==SQLITE_ROW) rows.push_back({{"seat",q.text_col(0)},{"type",q.text_col(1)},
            {"start",sqlite3_column_int64(q.p,2)},{"end",sqlite3_column_int64(q.p,3)},
            {"duration",sqlite3_column_int64(q.p,4)},{"status",q.text_col(5)}});
        return rows;
    }
};
struct Source {std::string url; unsigned generation;};
class Service {
    std::mutex mutex_;
    Db db_;
    const std::string id_;
    const bool demo_;
    Config cfg_;
    std::string url_, camera_state_="waiting", jpeg_;
    unsigned generation_=1;
    Engine engine_{cfg_};
    std::vector<Box> people_;
    Ms next_prune_=0;
    void prune(Stamp at){
        if(at.steady<next_prune_) return;
        db_.prune(id_,at.wall-30LL*86400000LL); next_prune_=at.steady+3600000;
    }
public:
    Service(const std::string& file,std::string id,bool demo,std::string source):db_(file),id_(std::move(id)),demo_(demo),url_(std::move(source)){
        if(!valid_id(id_)) throw std::invalid_argument("无效的摄像头编号");
        validate_rtsp(url_);
        if(!db_.load(id_,cfg_,url_)&&demo_) cfg_.seats={{"A01",{{.08,.20},{.46,.20},{.46,.89},{.08,.89}}},{"A02",{{.53,.20},{.92,.20},{.92,.89},{.53,.89}}}};
        db_.recover(id_); prune(now());
        engine_=Engine(cfg_);
    }
    Source source(){std::lock_guard<std::mutex> lock(mutex_);return {url_,generation_};}
    json settings(){
        std::lock_guard<std::mutex> lock(mutex_);
        auto j=config_json(cfg_);j["camera_id"]=id_;j["configured"]=!url_.empty();j["demo"]=demo_;return j;
    }
    void save(const json& j){
        auto fresh=parse_config(j);
        std::optional<std::string> replacement;
        if(j.contains("rtsp_url")){
            if(demo_) throw std::invalid_argument("演示模式不接受摄像头地址");
            replacement=j.at("rtsp_url").get<std::string>();validate_rtsp(*replacement);
        }
        std::lock_guard<std::mutex> lock(mutex_);
        const auto url=replacement.value_or(url_);
        db_.save(id_,fresh,url);
        db_.events(id_,engine_.interrupt());
        ++generation_; url_=url;cfg_=std::move(fresh);engine_=Engine(cfg_);
        jpeg_.clear();people_.clear();camera_state_="waiting";
    }
    void frame(unsigned generation,const std::vector<Box>& persons,const std::vector<Box>& phones,Stamp at){
        std::lock_guard<std::mutex> lock(mutex_);
        if(generation!=generation_) return;
        db_.events(id_,engine_.update(persons,phones,at));prune(at);people_=persons;camera_state_="online";
    }
    void preview(unsigned generation,std::string data){
        std::lock_guard<std::mutex> lock(mutex_);
        if(generation==generation_) jpeg_=std::move(data);
    }
    void interrupt(unsigned generation,std::string state){
        std::lock_guard<std::mutex> lock(mutex_);
        if(generation!=generation_) return;
        db_.events(id_,engine_.interrupt());
        jpeg_.clear();people_.clear();camera_state_=std::move(state);
    }
    json live(){
        std::lock_guard<std::mutex> lock(mutex_);
        json seats=json::array(),people=json::array();
        for(const auto& s:engine_.view()) seats.push_back({{"id",s.id},{"presence",s.presence},{"phone",s.phone},{"away_ms",s.away_ms}});
        for(const auto& b:people_) if(b.track>0) people.push_back({{"box",{b.x,b.y,b.w,b.h}},{"track",b.track}});
        return {{"camera_state",camera_state_},{"preview",!jpeg_.empty()},{"seats",seats},{"people",people}};
    }
    std::string jpeg(){std::lock_guard<std::mutex> lock(mutex_);return jpeg_;}
    json events(){std::lock_guard<std::mutex> lock(mutex_);return db_.recent(id_);}
};
}
