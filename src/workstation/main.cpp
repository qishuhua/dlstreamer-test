#include "pipeline.hpp"
#include <httplib.h>
#include <atomic>
#include <csignal>
#include <filesystem>
#include <sys/stat.h>

namespace ws=workstation;
static_assert(std::atomic<bool>::is_always_lock_free);
static std::atomic<bool> stopping{false};
static void signal_stop(int){stopping.store(true,std::memory_order_relaxed);}
static bool local_host(const std::string& host){
    for(const std::string prefix:{"127.0.0.1","localhost","[::1]"}){
        if(host==prefix) return true;
        if(host.rfind(prefix+":",0)==0){
            const auto port=host.substr(prefix.size()+1);
            return !port.empty()&&port.size()<=5&&std::all_of(port.begin(),port.end(),[](char c){return c>='0'&&c<='9';});
        }
    }
    return false;
}
static void send(httplib::Response& response,const ws::json& data,int status=200){
    response.status=status;response.set_content(data.dump(-1,' ',false,ws::json::error_handler_t::replace),"application/json");
}
static void loop(ws::Service& service,bool demo){
    unsigned demo_generation=0;
    ws::Ms start=0;
    auto delay=[](int ticks){for(int i=0;i<ticks&&!stopping;++i) std::this_thread::sleep_for(std::chrono::milliseconds(200));};
    while(!stopping){
        const auto src=service.source();
        try{
            if(demo){
                const auto at=ws::now();
                if(demo_generation!=src.generation){demo_generation=src.generation;start=at.steady;}
                const auto phase=(at.steady-start)%28000;
                if(phase>=23000&&phase<26000) service.interrupt(src.generation,"offline");
                else {
                    std::vector<ws::Box> persons{{.61,.15,.20,.65,.95,2}},phones;
                    if(phase<10000||phase>=18000) persons.push_back({.14,.15,.24,.65,.93,1});
                    if(phase>=4000&&phase<8500) phones.push_back({.24,.43,.04,.06,.86});
                    service.frame(src.generation,persons,phones,at);
                }
                delay(1);
                continue;
            }
            if(src.url.empty()){
                service.interrupt(src.generation,"unconfigured");delay(2);continue;
            }
            service.interrupt(src.generation,"connecting");
            ws::live_pipeline(service,src,[]{return stopping!=0;});
        }catch(const std::exception& error){
            // No GStreamer error strings, stream URLs or credentials are written to logs.
            std::cerr<<error.what()<<'\n';
            try{service.interrupt(src.generation,"offline");}catch(...){std::cerr<<"无法保存断流状态\n";}
            delay(15);
        }
    }
    try{service.interrupt(service.source().generation,"offline");}catch(...){std::cerr<<"无法保存终止状态\n";}
}
int main(){
    try {
        ::umask(0077);
        std::signal(SIGINT,signal_stop);std::signal(SIGTERM,signal_stop);
        gst_init(nullptr,nullptr);
        const bool demo=ws::env("WORKSTATION_DEMO","0")=="1";
        const auto camera=ws::env("WORKSTATION_CAMERA_ID",demo?"demo-camera":"camera-01");
        const std::filesystem::path data=ws::env("WORKSTATION_DATA","/data");
        std::filesystem::create_directories(data);
        ws::Service service((data/"workstation.sqlite3").string(),camera,demo,ws::env("WORKSTATION_RTSP"));
        httplib::Server server;
        server.set_payload_max_length(64*1024);
        server.set_read_timeout(5,0);
        server.set_pre_routing_handler([](const httplib::Request& q,httplib::Response& r){
            if(local_host(q.get_header_value("Host"))) return httplib::Server::HandlerResponse::Unhandled;
            send(r,{{"error","只允许通过 localhost 或回环地址访问"}},403);
            return httplib::Server::HandlerResponse::Handled;
        });
        server.set_default_headers({
            {"Cache-Control","no-store"},{"X-Content-Type-Options","nosniff"},{"Referrer-Policy","no-referrer"},
            {"Content-Security-Policy","default-src 'self'; img-src 'self'; object-src 'none'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'"}
        });
        if(!server.set_mount_point("/",ws::env("WORKSTATION_WEB","/opt/workstation/web"))) throw std::runtime_error("缺少工位管理网页");
        server.Get("/health",[](const auto&,auto& r){send(r,{{"ok",true}});});
        server.Get("/api/config",[&](const auto&,auto& r){send(r,service.settings());});
        server.Put("/api/config",[&](const httplib::Request& q,auto& r){
            if(q.get_header_value("X-Requested-With")!="Workstation" ||
                q.get_header_value("Content-Type").substr(0,16)!="application/json"){
                send(r,{{"error","仅允许从本站以 JSON 修改配置"}},403);return;
            }
            try{service.save(ws::json::parse(q.body));send(r,service.settings());}
            catch(const ws::json::exception&){send(r,{{"error","配置格式无效"}},400);}
            catch(const std::invalid_argument& e){send(r,{{"error",e.what()}},400);}
            catch(...){send(r,{{"error","无法写入配置数据库"}},500);}
        });
        server.Get("/api/state",[&](const auto&,auto& r){send(r,service.live());});
        server.Get("/api/events",[&](const auto&,auto& r){send(r,service.events());});
        server.Get("/api/preview.jpg",[&](const auto&,auto& r){
            auto frame=service.jpeg();
            if(frame.empty()){r.status=404;return;}
            r.set_content(std::move(frame),"image/jpeg");
        });
        const auto port_text=ws::env("WORKSTATION_PORT","8080");
        size_t digits=0;
        const int port=std::stoi(port_text,&digits);
        if(digits!=port_text.size()) throw std::runtime_error("管理页面端口无效");
        const auto address=ws::env("WORKSTATION_LISTEN","127.0.0.1");
        if(port<1||port>65535||!server.bind_to_port(address,port)) throw std::runtime_error("无法监听管理页面端口");
        std::thread worker([&]{loop(service,demo);});
        std::thread http([&]{if(!server.listen_after_bind()) signal_stop(0);});
        std::cout<<"工位监测服务已启动"<<(demo?"（合成演示）":"")<<std::endl;
        while(!stopping) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        server.stop();http.join();worker.join();
        return 0;
    } catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
