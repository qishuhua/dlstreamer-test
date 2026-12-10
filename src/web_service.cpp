#include "web_service.hpp"
#include "base64.hpp"
#include "feishu.hpp"
#include "platform.hpp"
#include <httplib.h>
#include <nlohmann/json.hpp>
#include <sqlite3.h>
#include <atomic>
#include <csignal>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <thread>

using Json=nlohmann::json;

namespace {
std::atomic<httplib::Server*> g_server{nullptr};
extern "C" void handle_signal(int) {
    platform::request_stop();
    auto* s=g_server.load();
    if(s) {
        s->stop();
    }
}
class Settings {
    std::string path_;
    std::mutex mutex_;
    sqlite3* open() {
        sqlite3* db=nullptr;
        if(sqlite3_open_v2(path_.c_str(),&db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE,nullptr)!=SQLITE_OK) {
            if(db) sqlite3_close(db);
            throw std::runtime_error("cannot open settings database");
        }
        sqlite3_busy_timeout(db,5000);
        char* err=nullptr;
        if(sqlite3_exec(db,"CREATE TABLE IF NOT EXISTS config(k TEXT PRIMARY KEY,v TEXT NOT NULL);",nullptr,nullptr,&err)!=SQLITE_OK) {
            std::string msg=err?err:"sqlite error";
            sqlite3_free(err);
            sqlite3_close(db);
            throw std::runtime_error(msg);
        }
        return db;
    }
public:
    explicit Settings(std::string path):path_(std::move(path)) {}
    Json all() {
        std::lock_guard<std::mutex> lock(mutex_);
        sqlite3* db=open();
        Json out=Json::object();
        sqlite3_stmt* st=nullptr;
        if(sqlite3_prepare_v2(db,"SELECT k,v FROM config",-1,&st,nullptr)==SQLITE_OK) {
            while(sqlite3_step(st)==SQLITE_ROW) {
                auto* k=sqlite3_column_text(st,0);
                auto* v=sqlite3_column_text(st,1);
                if(k&&v) {
                    out[reinterpret_cast<const char*>(k)]=reinterpret_cast<const char*>(v);
                }
            }
            sqlite3_finalize(st);
        }
        sqlite3_close(db);
        return out;
    }
    void set(const Json& values) {
        if(values.empty()) {
            return;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        sqlite3* db=open();
        char* err=nullptr;
        if(sqlite3_exec(db,"BEGIN IMMEDIATE;",nullptr,nullptr,&err)!=SQLITE_OK) {
            std::string msg=err?err:"sqlite error";
            sqlite3_free(err);
            sqlite3_close(db);
            throw std::runtime_error(msg);
        }
        bool failed=false;
        for(auto& [k,v]:values.items()) {
            if(!v.is_string()) {
                continue;
            }
            sqlite3_stmt* st=nullptr;
            if(sqlite3_prepare_v2(db,"INSERT INTO config(k,v) VALUES(?,?) ON CONFLICT(k) DO UPDATE SET v=excluded.v",-1,&st,nullptr)==SQLITE_OK) {
                sqlite3_bind_text(st,1,k.c_str(),-1,SQLITE_TRANSIENT);
                sqlite3_bind_text(st,2,v.get<std::string>().c_str(),-1,SQLITE_TRANSIENT);
                if(sqlite3_step(st)!=SQLITE_DONE) {
                    failed=true;
                }
                sqlite3_finalize(st);
            } else {
                failed=true;
            }
            if(failed) break;
        }
        if(failed) {
            sqlite3_exec(db,"ROLLBACK;",nullptr,nullptr,nullptr);
        } else {
            sqlite3_exec(db,"COMMIT;",nullptr,nullptr,nullptr);
        }
        sqlite3_close(db);
        if(failed) {
            throw std::runtime_error("settings save failed");
        }
    }
    std::string get(const std::string& k,const std::string& fallback="") {
        auto values=all();
        auto it=values.find(k);
        return it==values.end()?fallback:it->get<std::string>();
    }
};
Json gallery_people(const std::string& gallery_path) {
    Json people=Json::array();
    std::map<std::string,size_t> index;
    sqlite3* db=nullptr;
    if(sqlite3_open_v2(gallery_path.c_str(),&db,SQLITE_OPEN_READWRITE,nullptr)!=SQLITE_OK) {
        if(db) sqlite3_close(db);
        return people;
    }
    sqlite3_stmt* st=nullptr;
    if(sqlite3_prepare_v2(db,
        "SELECT p.id,p.name,e.id FROM persons p LEFT JOIN embeddings e ON p.id=e.person_id "
        "ORDER BY p.id,e.id",-1,&st,nullptr)==SQLITE_OK) {
        while(sqlite3_step(st)==SQLITE_ROW) {
            auto* id=sqlite3_column_text(st,0);
            auto* name=sqlite3_column_text(st,1);
            if(!id||!name) {
                continue;
            }
            std::string sid=reinterpret_cast<const char*>(id);
            auto it=index.find(sid);
            if(it==index.end()) {
                index[sid]=people.size();
                people.push_back({{"id",sid},
                    {"name",reinterpret_cast<const char*>(name)},
                    {"faces",Json::array()}});
            }
            if(sqlite3_column_type(st,2)!=SQLITE_NULL) {
                people[index[sid]]["faces"].push_back(sqlite3_column_int(st,2));
            }
        }
        sqlite3_finalize(st);
    }
    sqlite3_close(db);
    return people;
}
int gallery_exec(const std::string& gallery_path,const std::string& sql,const std::function<int(sqlite3_stmt*)>& bind) {
    sqlite3* db=nullptr;
    sqlite3_stmt* st=nullptr;
    int changes=-1;
    if(sqlite3_open_v2(gallery_path.c_str(),&db,SQLITE_OPEN_READWRITE,nullptr)==SQLITE_OK
        &&sqlite3_prepare_v2(db,sql.c_str(),-1,&st,nullptr)==SQLITE_OK
        &&(!bind||bind(st)==0)
        &&sqlite3_step(st)==SQLITE_DONE) {
        changes=sqlite3_changes(db);
    }
    if(st) sqlite3_finalize(st);
    if(db) sqlite3_close(db);
    return changes;
}
bool validate_rtsp(const std::string& url) {
    // mirrors the historical checks: scheme, hostname, no port 0, sane length,
    // no fragment or control characters
    if(url.size()>4096||url.rfind("rtsp://",0)!=0&&url.rfind("rtsps://",0)!=0) {
        return false;
    }
    size_t scheme=url.find("://");
    if(scheme==std::string::npos) {
        return false;
    }
    size_t host_begin=scheme+3;
    if(host_begin>=url.size()||url[host_begin]=='/'||url.find_first_of("\n\r\t",(size_t)0)!=std::string::npos) {
        return false;
    }
    size_t host_end=url.find("/#",host_begin);
    std::string rest=url.substr(host_begin,url.find('#')==std::string::npos?url.size():url.find('#')-host_begin);
    if(url.find('#')!=std::string::npos) {
        return false;
    }
    size_t slash=rest.find('/');
    std::string authority=slash==std::string::npos?rest:rest.substr(0,slash);
    size_t at=authority.rfind('@');
    if(at!=std::string::npos) {
        authority=authority.substr(at+1);
    }
    size_t colon=authority.find(':');
    std::string host=colon==std::string::npos?authority:authority.substr(0,colon);
    std::string port=colon==std::string::npos?"":authority.substr(colon+1);
    if(host.empty()||host.find_first_of(" ")!=std::string::npos) {
        return false;
    }
    if(!port.empty()) {
        for(char c:port) {
            if(c<'0'||c>'9') {
                return false;
            }
        }
        if(port=="0") {
            return false;
        }
    }
    return true;
}
bool validate_webhook(const std::string& url) {
    if(url.rfind("https://",0)!=0) {
        return false;
    }
    if(url.find('@')!=std::string::npos||url.find('?')!=std::string::npos||url.find('#')!=std::string::npos) {
        return false;
    }
    static const std::regex pattern(
        R"(https://(open\.feishu\.cn|open\.larksuite\.com)(:443)?/open-apis/bot/v2/hook/[A-Za-z0-9_-]+)");
    return std::regex_match(url,pattern);
}
// Files are read through the platform helper so UTF-8 paths (Chinese
// directories) work on Windows too.
std::string read_file(const std::string& path) {
    std::ifstream in=platform::ifstream_u8(path);
    if(!in) {
        throw std::runtime_error("cannot read "+path);
    }
    std::ostringstream ss;
    ss<<in.rdbuf();
    return ss.str();
}
}
namespace web {
int serve(Options opt,WorkerControl hooks) {
    httplib::Server svr;
    g_server=&svr;
    std::signal(SIGINT,handle_signal);
    std::signal(SIGTERM,handle_signal);
    svr.set_payload_max_length(16*1024*1024);
    svr.set_default_headers({
        {"Cache-Control","no-store"},
        {"X-Content-Type-Options","nosniff"},
        {"X-Frame-Options","DENY"},
        {"Content-Security-Policy","default-src 'self'; script-src 'self'; style-src 'self'; img-src 'self' blob:; frame-ancestors 'none'"}});
    Settings settings(opt.data_dir+"/settings.db");
    const std::string gallery_path=opt.data_dir+"/gallery.db";
    const std::string preview_path=opt.data_dir+"/preview.jpg";
    std::mutex worker_mutex;  // serializes start/stop calls
    auto running_now=[&]{ return hooks.running(); };
    auto enabled=[&]{ return settings.all().value("enabled","0")=="1"; };
    auto restart_if_enabled=[&]{
        std::lock_guard<std::mutex> lock(worker_mutex);
        hooks.stop();
        if(enabled()) {
            hooks.start();
        }
    };
    // supervision: keep the worker alive while enabled
    std::thread supervisor([&]{
        for(;;) {
            std::this_thread::sleep_for(std::chrono::seconds(3));
            if(g_server.load()==nullptr) {
                continue;
            }
            try {
                if(enabled()&&!running_now()) {
                    std::lock_guard<std::mutex> lock(worker_mutex);
                    if(!running_now()) {
                        hooks.start();
                    }
                }
            } catch(const std::exception& e) {
                std::cerr<<"worker supervisor error: "<<e.what()<<"\n";
            }
        }
    });
    supervisor.detach();
    auto reply_error=[&](httplib::Response& res,int code,const std::string& msg) {
        res.status=code;
        res.set_content(Json{{"error",msg}}.dump(-1,' ',false,Json::error_handler_t::replace),"application/json; charset=utf-8");
    };
    svr.Get("/api/state",[&](const httplib::Request&,httplib::Response& res) {
        Json cfg;
        try {
            cfg=settings.all();
        } catch(const std::exception& e) {
            return reply_error(res,500,e.what());
        }
        auto cooldown_min=[&cfg]() {
            try {
                int s=std::stoi(cfg.value("alert_cooldown","600"));
                return s>=60?s/60:1;
            } catch(...) {
                return 10;
            }
        }();
        Json out={{"people",gallery_people(gallery_path)},
            {"camera_name",cfg.value("camera_name","")},
            {"rtsp_configured",!cfg.value("rtsp_url","").empty()},
            {"rtsp_url",cfg.value("rtsp_url","")},
            {"webhook_configured",!cfg.value("webhook","").empty()},
            {"webhook",cfg.value("webhook","")},
            {"secret_configured",!cfg.value("secret","").empty()},
            {"monitor_start",cfg.value("monitor_start","")},
            {"monitor_end",cfg.value("monitor_end","")},
            {"alert_cooldown_min",cooldown_min},
            {"running",running_now()},
            {"enabled",enabled()}};
        res.set_content(out.dump(-1,' ',false,Json::error_handler_t::replace),"application/json; charset=utf-8");
    });
    svr.Get("/preview.jpg",[&](const httplib::Request&,httplib::Response& res) {
        try {
            auto data=read_file(preview_path);
            res.set_content(data,"image/jpeg");
        } catch(...) {
            reply_error(res,404,"暂无预览画面");
        }
    });
    svr.Get("/stream.mjpg",[&](const httplib::Request&,httplib::Response& res) {
        if(!opt.wait_jpeg) {
            return reply_error(res,404,"直播流仅内嵌推理服务支持");
        }
        res.set_header("Cache-Control","no-store");
        uint64_t last_seq=0;
        res.set_chunked_content_provider(
            "multipart/x-mixed-replace; boundary=frame",
            [&](size_t,httplib::DataSink& sink) {
                try {
                    if(!sink.is_writable()) {
                        return false;
                    }
                    std::vector<unsigned char> jpeg;
                    last_seq=opt.wait_jpeg(last_seq,jpeg,250);
                    if(jpeg.empty()) {
                        return true;
                    }
                    std::string head="--frame\r\nContent-Type: image/jpeg\r\nContent-Length: "
                        +std::to_string(jpeg.size())+"\r\n\r\n";
                    if(!sink.write(head.data(),head.size())) {
                        return false;
                    }
                    if(!sink.write(reinterpret_cast<const char*>(jpeg.data()),(size_t)jpeg.size())) {
                        return false;
                    }
                    sink.write("\r\n",2);
                    return true;
                } catch(const std::exception& e) {
                    std::cerr<<"stream provider error: "<<e.what()<<"\n";
                    return false;
                } catch(...) {
                    std::cerr<<"stream provider unknown error\n";
                    return false;
                }
            },
            nullptr);
    });
    auto require_post=[&](const httplib::Request& req,httplib::Response& res)->bool {
        if(req.get_header_value("X-Requested-With")!="FaceAlert"
            ||req.get_header_value("Content-Type").rfind("application/json",0)!=0) {
            reply_error(res,403,"Invalid request");
            return false;
        }
        return true;
    };
    svr.Get("/",[&](const httplib::Request&,httplib::Response& res) {
        try {
            res.set_content(read_file(opt.web_dir+"/index.html"),"text/html; charset=utf-8");
        } catch(...) {
            reply_error(res,404,"页面文件缺失");
        }
    });
    svr.Get("/app.js",[&](const httplib::Request&,httplib::Response& res) {
        try {
            res.set_content(read_file(opt.web_dir+"/app.js"),"application/javascript; charset=utf-8");
        } catch(...) {
            reply_error(res,404,"脚本文件缺失");
        }
    });
    svr.Get("/style.css",[&](const httplib::Request&,httplib::Response& res) {
        try {
            res.set_content(read_file(opt.web_dir+"/style.css"),"text/css; charset=utf-8");
        } catch(...) {
            reply_error(res,404,"样式文件缺失");
        }
    });
    svr.Post("/api/camera",[&](const httplib::Request& req,httplib::Response& res) {
        if(!require_post(req,res)) return;
        try {
            auto body=Json::parse(req.body);
            auto name=body.value("name","");
            auto rtsp=body.value("rtsp","");
            if(name.empty()||name.size()>100) {
                throw std::runtime_error("摄像机名称不能为空且最多 100 个字符");
            }
            if(!validate_rtsp(rtsp)) {
                throw std::runtime_error("RTSP 地址不合法，请检查 rtsp:// 或 rtsps:// 地址");
            }
            settings.set(Json{{"camera_name",name},{"rtsp_url",rtsp}});
            restart_if_enabled();
            res.set_content(Json{{"ok",true}}.dump(-1,' ',false,Json::error_handler_t::replace),"application/json; charset=utf-8");
        } catch(const std::exception& e) {
            reply_error(res,400,e.what());
        }
    });
    svr.Post("/api/enroll",[&](const httplib::Request& req,httplib::Response& res) {
        if(!require_post(req,res)) return;
        try {
            auto body=Json::parse(req.body);
            auto id=body.value("id","");
            auto name=body.value("name","");
            static const std::regex id_pattern(R"([A-Za-z0-9_-]{1,64})");
            if(!std::regex_match(id,id_pattern)||name.empty()||name.size()>100) {
                throw std::runtime_error("人员编号格式不正确或姓名无效");
            }
            if(body.value("consent",false)!=true) {
                throw std::runtime_error("请确认已获得人脸数据处理授权");
            }
            auto photo_b64=body.value("photo","");
            std::string photo;
            if(!util::base64_decode(photo_b64,photo)||photo.empty()) {
                throw std::runtime_error("仅支持不超过 8MB 的 JPEG/PNG");
            }
            if(photo.size()>8*1024*1024) {
                throw std::runtime_error("仅支持不超过 8MB 的 JPEG/PNG");
            }
            bool jpeg=photo.size()>=3&&photo[0]=='\xff'&&photo[1]=='\xd8'&&photo[2]=='\xff';
            bool png=photo.size()>=8&&photo[0]=='\x89'&&photo[1]=='P'&&photo[2]=='N'&&photo[3]=='G';
            if(!jpeg&&!png) {
                throw std::runtime_error("仅支持不超过 8MB 的 JPEG/PNG");
            }
            hooks.enroll(id,name,photo);
            restart_if_enabled();
            res.set_content(Json{{"ok",true}}.dump(-1,' ',false,Json::error_handler_t::replace),"application/json; charset=utf-8");
        } catch(const std::exception& e) {
            reply_error(res,400,e.what());
        }
    });
    svr.Post("/api/rename",[&](const httplib::Request& req,httplib::Response& res) {
        if(!require_post(req,res)) return;
        try {
            auto body=Json::parse(req.body);
            auto id=body.value("id","");
            auto name=body.value("name","");
            if(id.empty()||name.empty()||name.size()>100) {
                throw std::runtime_error("姓名不能为空且最多 100 个字符");
            }
            auto changes=gallery_exec(gallery_path,
                "UPDATE persons SET name=? WHERE id=?",
                [&](sqlite3_stmt* st){
                    sqlite3_bind_text(st,1,name.c_str(),-1,SQLITE_TRANSIENT);
                    return sqlite3_bind_text(st,2,id.c_str(),-1,SQLITE_TRANSIENT);
                });
            if(changes<0) {
                throw std::runtime_error("改名失败");
            }
            if(changes==0) {
                throw std::runtime_error("人员不存在");
            }
            restart_if_enabled();
            res.set_content(Json{{"ok",true}}.dump(-1,' ',false,Json::error_handler_t::replace),"application/json; charset=utf-8");
        } catch(const std::exception& e) {
            reply_error(res,400,e.what());
        }
    });
    svr.Post("/api/remove_face",[&](const httplib::Request& req,httplib::Response& res) {
        if(!require_post(req,res)) return;
        try {
            auto body=Json::parse(req.body);
            long long eid=body.value("eid",(long long)-1);
            auto changes=gallery_exec(gallery_path,
                "DELETE FROM embeddings WHERE id=?",
                [&](sqlite3_stmt* st){
                    return sqlite3_bind_int64(st,1,eid);
                });
            if(changes<0) {
                throw std::runtime_error("删除失败");
            }
            if(changes==0) {
                throw std::runtime_error("该人脸特征不存在");
            }
            restart_if_enabled();
            res.set_content(Json{{"ok",true}}.dump(-1,' ',false,Json::error_handler_t::replace),"application/json; charset=utf-8");
        } catch(const std::exception& e) {
            reply_error(res,400,e.what());
        }
    });
    svr.Post("/api/remove",[&](const httplib::Request& req,httplib::Response& res) {
        if(!require_post(req,res)) return;
        try {
            auto body=Json::parse(req.body);
            auto id=body.at("id").get<std::string>();
            sqlite3* db=nullptr;
            if(sqlite3_open_v2(gallery_path.c_str(),&db,SQLITE_OPEN_READWRITE,nullptr)!=SQLITE_OK) {
                if(db) sqlite3_close(db);
                throw std::runtime_error("cannot open gallery database");
            }
            sqlite3_stmt* st=nullptr;
            bool ok=sqlite3_prepare_v2(db,"DELETE FROM persons WHERE id=?",-1,&st,nullptr)==SQLITE_OK
                &&sqlite3_bind_text(st,1,id.c_str(),-1,SQLITE_TRANSIENT)==SQLITE_OK
                &&sqlite3_step(st)==SQLITE_DONE;
            if(st) sqlite3_finalize(st);
            sqlite3_close(db);
            if(!ok) {
                throw std::runtime_error("删除失败");
            }
            restart_if_enabled();
            res.set_content(Json{{"ok",true}}.dump(-1,' ',false,Json::error_handler_t::replace),"application/json; charset=utf-8");
        } catch(const std::exception& e) {
            reply_error(res,400,e.what());
        }
    });
    svr.Post("/api/feishu",[&](const httplib::Request& req,httplib::Response& res) {
        if(!require_post(req,res)) return;
        try {
            auto body=Json::parse(req.body);
            auto webhook=body.value("webhook","");
            if(!webhook.empty()&&!validate_webhook(webhook)) {
                throw std::runtime_error("仅允许飞书/Lark 官方机器人 Webhook");
            }
            Json cfg=settings.all();
            if(webhook.empty()&&cfg.value("webhook","").empty()) {
                throw std::runtime_error("请输入 Webhook");
            }
            Json values=Json::object();
            if(!webhook.empty()) {
                values["webhook"]=webhook;
            }
            if(body.value("clear_secret",false)) {
                values["secret"]="";
            } else if(!body.value("secret","").empty()) {
                values["secret"]=body.value("secret","");
            }
            settings.set(values);
            restart_if_enabled();
            res.set_content(Json{{"ok",true}}.dump(-1,' ',false,Json::error_handler_t::replace),"application/json; charset=utf-8");
        } catch(const std::exception& e) {
            reply_error(res,400,e.what());
        }
    });
    svr.Post("/api/monitor",[&](const httplib::Request& req,httplib::Response& res) {
        if(!require_post(req,res)) return;
        try {
            auto body=Json::parse(req.body);
            static const std::regex hhmm(R"((([01]\d)|2[0-3]):[0-5]\d)");
            auto start=body.value("monitor_start","");
            auto end=body.value("monitor_end","");
            if((!start.empty()&&!std::regex_match(start,hhmm))||(!end.empty()&&!std::regex_match(end,hhmm))) {
                throw std::runtime_error("时间格式应为 HH:MM");
            }
            int cooldown_min=body.value("alert_cooldown_min",10);
            if(cooldown_min<1||cooldown_min>1440) {
                throw std::runtime_error("通知间隔应在 1-1440 分钟之间");
            }
            settings.set(Json{{"monitor_start",start},
                {"monitor_end",end},
                {"alert_cooldown",std::to_string(cooldown_min*60)}});
            restart_if_enabled();
            res.set_content(Json{{"ok",true}}.dump(-1,' ',false,Json::error_handler_t::replace),"application/json; charset=utf-8");
        } catch(const std::exception& e) {
            reply_error(res,400,e.what());
        }
    });
    svr.Post("/api/test",[&](const httplib::Request& req,httplib::Response& res) {
        if(!require_post(req,res)) return;
        try {
            auto cfg=settings.all();
            auto url=cfg.value("webhook","");
            if(!validate_webhook(url)) {
                throw std::runtime_error("仅允许飞书/Lark 官方机器人 Webhook");
            }
            if(!feishu::post(url,cfg.value("secret",""),"人员识别告警服务：机器人连接测试")) {
                throw std::runtime_error("飞书测试失败，请检查网络及机器人配置");
            }
            res.set_content(Json{{"ok",true}}.dump(-1,' ',false,Json::error_handler_t::replace),"application/json; charset=utf-8");
        } catch(const std::exception& e) {
            reply_error(res,400,e.what());
        }
    });
    svr.Post("/api/start",[&](const httplib::Request& req,httplib::Response& res) {
        if(!require_post(req,res)) return;
        try {
            auto cfg=settings.all();
            if(cfg.value("rtsp_url","").empty()) {
                throw std::runtime_error("请先配置 RTSP 地址");
            }
            settings.set(Json{{"enabled","1"}});
            {
                std::lock_guard<std::mutex> lock(worker_mutex);
                hooks.start();
            }
            res.set_content(Json{{"ok",true}}.dump(-1,' ',false,Json::error_handler_t::replace),"application/json; charset=utf-8");
        } catch(const std::exception& e) {
            reply_error(res,400,e.what());
        }
    });
    svr.Post("/api/stop",[&](const httplib::Request& req,httplib::Response& res) {
        if(!require_post(req,res)) return;
        try {
            settings.set(Json{{"enabled","0"}});
            {
                std::lock_guard<std::mutex> lock(worker_mutex);
                hooks.stop();
            }
            res.set_content(Json{{"ok",true}}.dump(-1,' ',false,Json::error_handler_t::replace),"application/json; charset=utf-8");
        } catch(const std::exception& e) {
            reply_error(res,400,e.what());
        }
    });
    svr.set_exception_handler([](const httplib::Request&,httplib::Response& res,std::exception_ptr ep) {
        std::string msg="unknown";
        try {
            if(ep) {
                std::rethrow_exception(ep);
            }
        } catch(const std::exception& e) {
            msg=e.what();
        } catch(...) {
            msg="non-std exception";
        }
        std::cerr<<"request failed: "<<msg<<"\n";
        res.status=500;
        res.set_content(Json{{"error","操作失败，请检查服务日志"}}.dump(-1,' ',false,Json::error_handler_t::replace),"application/json; charset=utf-8");
    });
    std::cout<<"management service listening on http://"<<opt.host<<":"<<opt.port<<std::endl;
    if(!svr.listen(opt.host,opt.port)) {
        std::cerr<<"cannot bind "<<opt.host<<":"<<opt.port<<"\n";
        return 2;
    }
    return 0;
}
}
