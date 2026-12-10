// Linux face-alert web service: management UI + supervision of the GStreamer
// worker process (face-worker). Same routes and settings as the Windows build.
#include "web_service.hpp"
#include <signal.h>
#include <sqlite3.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <nlohmann/json.hpp>
#include <thread>
#include <vector>

using Json=nlohmann::json;
static std::atomic<bool> g_stop{false};
static std::atomic<pid_t> g_pid{-1};
static std::mutex g_mutex;
static std::string g_data_dir="data";
static std::string g_worker_binary="/opt/app/face-worker";

static Json settings_snapshot() {
    Json out=Json::object();
    sqlite3* db=nullptr;
    auto path=g_data_dir+"/settings.db";
    if(sqlite3_open_v2(path.c_str(),&db,SQLITE_OPEN_READONLY,nullptr)!=SQLITE_OK) {
        if(db) sqlite3_close(db);
        return out;
    }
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
static bool worker_alive() {
    auto pid=g_pid.load();
    if(pid<=0) {
        return false;
    }
    int status=0;
    auto r=waitpid(pid,&status,WNOHANG);
    if(r==pid||(r<0&&errno==ECHILD)) {
        g_pid=-1;
        return false;
    }
    return true;
}
static void worker_start_locked() {
    if(worker_alive()) {
        return;
    }
    auto cfg=settings_snapshot();
    std::vector<std::string> envs;
    auto add=[&](const char* k,const char* sk){
        auto it=cfg.find(sk);
        std::string v=it!=cfg.end()&&it->is_string()?it->get<std::string>():std::string();
        envs.push_back(std::string(k)+"="+v);
    };
    envs.push_back("SOURCE_TYPE=rtsp");
    add("RTSP_URL","rtsp_url");
    add("CAMERA_NAME","camera_name");
    envs.push_back("CAMERA_ID=camera-01");
    add("FEISHU_WEBHOOK_URL","webhook");
    add("FEISHU_WEBHOOK_SECRET","secret");
    envs.push_back("GALLERY_DB="+g_data_dir+"/gallery.db");
    std::vector<char*> envp;
    for(auto& e:envs) {
        envp.push_back(e.data());
    }
    extern char** environ;
    for(char** e=environ;*e;++e) {
        envp.push_back(*e);
    }
    envp.push_back(nullptr);
    std::vector<char*> argv;
    argv.push_back(g_worker_binary.data());
    argv.push_back(nullptr);
    pid_t pid=0;
    if(posix_spawn(&pid,g_worker_binary.c_str(),nullptr,nullptr,argv.data(),envp.data())!=0) {
        throw std::runtime_error("cannot spawn worker");
    }
    g_pid=pid;
}
static void worker_stop_locked() {
    auto pid=g_pid.load();
    if(pid<=0) {
        return;
    }
    kill(pid,SIGTERM);
    for(int i=0;i<120;++i) {
        int status=0;
        auto r=waitpid(pid,&status,WNOHANG);
        if(r==pid||(r<0&&errno==ECHILD)) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    kill(pid,SIGKILL);
    int status=0;
    waitpid(pid,&status,0);
    g_pid=-1;
}
static void handle_signal(int) {
    g_stop=true;
}
static int spawn_wait(const std::vector<std::string>& args) {
    std::vector<char*> argv;
    for(auto& a:args) {
        argv.push_back(const_cast<char*>(a.data()));
    }
    argv.push_back(nullptr);
    pid_t pid=0;
    if(posix_spawn(&pid,args.front().c_str(),nullptr,nullptr,argv.data(),environ)!=0) {
        return -1;
    }
    int status=0;
    if(waitpid(pid,&status,0)!=pid) {
        return -1;
    }
    return WIFEXITED(status)?WEXITSTATUS(status):-1;
}
int main() {
    signal(SIGINT,handle_signal);
    signal(SIGTERM,handle_signal);
    if(const char* d=std::getenv("FACE_DATA_DIR")) {
        g_data_dir=d;
    }
    if(const char* b=std::getenv("FACE_WORKER_BINARY")) {
        g_worker_binary=b;
    }
    std::error_code ec;
    std::filesystem::create_directories(g_data_dir,ec);
    std::thread supervisor([]{
        while(!g_stop) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            bool want=settings_snapshot().value("enabled","0")=="1";
            if(g_stop) {
                return;
            }
            if(want&&!worker_alive()) {
                std::lock_guard<std::mutex> lock(g_mutex);
                if(!g_stop&&!worker_alive()) {
                    try {
                        worker_start_locked();
                    } catch(const std::exception& e) {
                        std::cerr<<"worker supervisor error: "<<e.what()<<"\n";
                    }
                }
            }
        }
    });
    supervisor.detach();
    web::Options opt;
    opt.data_dir=g_data_dir;
    opt.web_dir=std::getenv("FACE_WEB_DIR")?std::getenv("FACE_WEB_DIR"):"/opt/app/web";
    opt.host=std::getenv("WEB_HOST")?std::getenv("WEB_HOST"):"0.0.0.0";
    opt.port=std::getenv("WEB_PORT")?std::atoi(std::getenv("WEB_PORT")):8080;
    opt.worker_binary=g_worker_binary;
    web::WorkerControl hooks;
    hooks.running=[]{ return worker_alive(); };
    hooks.start=[]{
        std::lock_guard<std::mutex> lock(g_mutex);
        worker_start_locked();
    };
    hooks.stop=[]{
        std::lock_guard<std::mutex> lock(g_mutex);
        worker_stop_locked();
    };
    hooks.enroll=[&](const std::string& id,const std::string& name,const std::string& bytes) {
        auto tmp=g_data_dir+"/enroll_tmp_"+std::to_string(getpid())+".jpg";
        {
            FILE* f=fopen(tmp.c_str(),"wb");
            if(!f) {
                throw std::runtime_error("cannot write temp file");
            }
            fwrite(bytes.data(),1,bytes.size(),f);
            fclose(f);
        }
        int rc;
        try {
            rc=spawn_wait({g_worker_binary,"--enroll",id,name,tmp});
        } catch(...) {
            std::remove(tmp.c_str());
            throw;
        }
        std::remove(tmp.c_str());
        if(rc!=0) {
            throw std::runtime_error("Enrollment requires exactly one detected face with a valid embedding");
        }
    };
    int rc=web::serve(opt,hooks);
    g_stop=true;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        worker_stop_locked();
    }
    return rc;
}
