#include "core.hpp"
#include "notifier.hpp"
#include <gst/gst.h>
#include <gst/app/gstappsink.h>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <thread>

using Clock=std::chrono::steady_clock;
static volatile std::sig_atomic_t stopping=0;
static void stop(int) { stopping=1; }
static std::string env(const char* k,const char* fallback="") {
    auto* p=std::getenv(k); return p&&*p?p:fallback;
}
static double number(const char* k,const char* fallback,double low,double high) {
    auto s=env(k,fallback); size_t n=0; auto v=std::stod(s,&n);
    if(n!=s.size()||!std::isfinite(v)||v<low||v>high) throw std::runtime_error(std::string("invalid ")+k);
    return v;
}
static unsigned integer(const char* k,const char* fallback,unsigned low,unsigned high) {
    auto v=number(k,fallback,low,high);
    if(v!=std::floor(v)) throw std::runtime_error(std::string("invalid ")+k);
    return static_cast<unsigned>(v);
}
static double seconds() {return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();}
struct Config {
    std::string source=env("SOURCE_TYPE","rtsp"), uri=env("RTSP_URL"), camera=env("CAMERA_DEVICE","/dev/video0"),
        name=env("CAMERA_NAME","camera"), device=env("INFERENCE_DEVICE","CPU"),
        backend=env("PREPROCESS_BACKEND","auto"), decode=env("DECODE_BACKEND","auto"), codec=env("RTSP_CODEC","h264"),
        model=env("FACE_MODEL_PATH","/opt/app/models/face-detection-retail-0004.xml"),
        proc=env("FACE_MODEL_PROC_PATH","/opt/app/models/face-detection-retail-0004.json");
    double threshold=number("DETECTION_THRESHOLD","0.60",0,1), absence=number("REARM_ABSENCE_SECONDS","3",0,3600),
        cooldown=number("ALERT_COOLDOWN_SECONDS","30",0,86400), timeout=number("FRAME_TIMEOUT_SECONDS","30",2,600),
        initial=number("RECONNECT_INITIAL_SECONDS","3",1,600), maximum=number("RECONNECT_MAX_SECONDS","30",1,600);
    unsigned confirm=integer("FACE_CONFIRM_FRAMES","2",1,1000), latency=integer("RTSP_LATENCY_MS","200",0,10000),
        interval=integer("INFERENCE_INTERVAL","1",0,100);
    bool track=env("ENABLE_TRACKING","1")=="1";
    void validate(bool smoke) const {
        if(!smoke&&source!="rtsp"&&source!="webcam") throw std::runtime_error("SOURCE_TYPE must be rtsp or webcam");
        if(!smoke&&source=="rtsp"&&uri.rfind("rtsp://",0)!=0&&uri.rfind("rtsps://",0)!=0) throw std::runtime_error("RTSP_URL required");
        if(device!="CPU"&&device!="GPU"&&device!="NPU"&&device!="AUTO"&&device.rfind("GPU.",0)!=0) throw std::runtime_error("invalid INFERENCE_DEVICE");
        if(backend!="auto"&&backend!="ie"&&backend!="opencv"&&backend!="va"&&backend!="va-surface-sharing") throw std::runtime_error("invalid PREPROCESS_BACKEND");
        if(decode!="auto"&&decode!="va") throw std::runtime_error("invalid DECODE_BACKEND");
        if(codec!="h264"&&codec!="h265") throw std::runtime_error("invalid RTSP_CODEC");
        if(backend=="va-surface-sharing"&&(source!="rtsp"||decode!="va"||device.rfind("GPU",0)!=0)) throw std::runtime_error("surface sharing requires RTSP + VA decoder + GPU");
        if(interval>1&&!track) throw std::runtime_error("inference interval >1 requires tracking");
        if(maximum<initial) throw std::runtime_error("reconnect maximum must be >= initial");
    }
};
struct GstUnref { void operator()(GstElement* p) const {if(p)gst_object_unref(p);} };
using Element=std::unique_ptr<GstElement,GstUnref>;
static Element named(GstElement* p,const char* name) {
    Element e(gst_bin_get_by_name(GST_BIN(p),name)); if(!e) throw std::runtime_error(std::string("missing element ")+name);return e;
}
static void source_setup(GstElement*,GstElement* src,gpointer data) {
    auto& c=*static_cast<const Config*>(data);
    if(g_object_class_find_property(G_OBJECT_GET_CLASS(src),"latency"))
        g_object_set(src,"latency",c.latency,nullptr);
    if(g_object_class_find_property(G_OBJECT_GET_CLASS(src),"protocols"))
        gst_util_set_object_arg(G_OBJECT(src),"protocols","tcp");
}
static Element make_pipeline(const Config& c,bool smoke) {
    std::string description;
    if(smoke) description="videotestsrc num-buffers=8 ! videoconvert ! video/x-raw,format=BGR";
    else if(c.source=="webcam") description="v4l2src name=input do-timestamp=true ! decodebin ! videoconvert ! video/x-raw,format=BGR";
    else if(c.decode=="va") description="rtspsrc name=input protocols=tcp ! rtp"+c.codec+"depay ! "+c.codec+"parse ! va"+c.codec+"dec"+
        (c.backend=="va-surface-sharing"||c.backend=="va" ? " ! video/x-raw(memory:VAMemory),format=NV12" : " ! videoconvert ! video/x-raw,format=BGR");
    else description="uridecodebin name=input ! videoconvert ! video/x-raw,format=BGR";
    description+=" ! queue max-size-buffers=2 max-size-bytes=0 max-size-time=0";
    if(!smoke) description+=" leaky=downstream";
    description+=" ! gvadetect name=detector ! queue";
    if(c.track) description+=" ! gvatrack tracking-type=short-term-imageless";
    description+=" ! gvametaconvert format=json add-empty-results=true ! appsink name=output sync=false max-buffers=4 drop=false";
    GError* err=nullptr;
    Element pipeline(gst_parse_launch(description.c_str(),&err));
    if(err) {g_error_free(err);throw std::runtime_error("pipeline parse failed; check installed GStreamer plugins");}
    if(!pipeline) throw std::runtime_error("pipeline creation failed");
    if(!smoke) {
        auto input=named(pipeline.get(),"input");
        if(c.source=="webcam") g_object_set(input.get(),"device",c.camera.c_str(),nullptr);
        else if(c.decode=="va") g_object_set(input.get(),"location",c.uri.c_str(),"latency",c.latency,nullptr);
        else {
            g_signal_connect(input.get(),"source-setup",G_CALLBACK(source_setup),const_cast<Config*>(&c));
            g_object_set(input.get(),"uri",c.uri.c_str(),nullptr);
        }
    }
    auto detector=named(pipeline.get(),"detector");
    g_object_set(detector.get(),"model",c.model.c_str(),"model-proc",c.proc.c_str(),"device",c.device.c_str(),
        "threshold",c.threshold,"inference-interval",std::max(1u,c.interval),nullptr);
    if(c.backend!="auto") gst_util_set_object_arg(G_OBJECT(detector.get()),"pre-process-backend",c.backend.c_str());
    return pipeline;
}
// Public DL Streamer GstGVAJSONMeta ABI: GstMeta followed by gchar* message.
// Discover its registered API at runtime; no private plugin symbols are linked.
struct JsonMeta {GstMeta meta; gchar* message;};
static const char* json_metadata(GstBuffer* buffer) {
    GType api=g_type_from_name("GstGVAJSONMetaAPI");
    if(!api) return nullptr;
    auto* meta=gst_buffer_get_meta(buffer,api);
    if(!meta||meta->info->size<sizeof(JsonMeta)) return nullptr;
    return reinterpret_cast<JsonMeta*>(meta)->message;
}
static bool run_pipeline(const Config& c,face::Presence& presence,Notifier& notifier,bool smoke) {
    auto pipeline=make_pipeline(c,smoke);
    auto sink=named(pipeline.get(),"output");
    std::unique_ptr<GstBus,decltype(&gst_object_unref)> bus(gst_element_get_bus(pipeline.get()),gst_object_unref);
    struct Cleanup {GstElement* p;~Cleanup(){gst_element_set_state(p,GST_STATE_NULL);}} cleanup{pipeline.get()};
    if(gst_element_set_state(pipeline.get(),GST_STATE_PLAYING)==GST_STATE_CHANGE_FAILURE) throw std::runtime_error("pipeline failed to start");
    unsigned frames=0; double last=seconds();
    while(!stopping) {
        std::unique_ptr<GstSample,decltype(&gst_sample_unref)> sample(gst_app_sink_try_pull_sample(GST_APP_SINK(sink.get()),100*GST_MSECOND),gst_sample_unref);
        if(sample) {
            auto* raw=json_metadata(gst_sample_get_buffer(sample.get()));
            if(raw) {
                try {
                    auto detections=face::parse(face::Json::parse(raw),c.threshold);
                    ++frames; last=seconds();
                    if(auto event=presence.update(detections,last)) {
                        auto now=std::time(nullptr); std::ostringstream msg;
                        msg<<"人脸出现告警\n监控点："<<c.name<<"\n时间(UTC)："<<std::put_time(std::gmtime(&now),"%FT%TZ")
                           <<"\n人脸数量："<<event->count<<"\n最高置信度："<<std::fixed<<std::setprecision(1)<<event->confidence*100<<"%";
                        std::cout<<msg.str()<<std::endl; if(!smoke) notifier.submit(msg.str());
                    }
                } catch(const std::exception&) {std::cerr<<"invalid inference metadata\n";}
            }
        }
        GstMessage* m=gst_bus_pop_filtered(bus.get(),static_cast<GstMessageType>(GST_MESSAGE_ERROR|GST_MESSAGE_EOS));
        if(m) {
            auto type=GST_MESSAGE_TYPE(m);gst_message_unref(m);
            if(type==GST_MESSAGE_ERROR) {std::cerr<<"GStreamer pipeline error (source credentials omitted)\n";return false;}
            if(type==GST_MESSAGE_EOS && !sample) break;
            if(type==GST_MESSAGE_EOS && sample) {
                // EOS also becomes observable through appsink after its last buffered sample.
            }
        }
        if(!sample&&gst_app_sink_is_eos(GST_APP_SINK(sink.get()))) break;
        if(seconds()-last>c.timeout) {std::cerr<<"metadata watchdog timeout\n";return false;}
    }
    std::cout<<"pipeline ended; metadata frames="<<frames<<std::endl;
    return smoke ? frames==8 : stopping!=0;
}
int main(int argc,char** argv) {
    try {
        bool smoke=argc==2&&std::string(argv[1])=="--smoke-test";
        Config c; if(smoke) {c.device="CPU";c.backend="auto";c.decode="auto";c.interval=1;}
        c.validate(smoke);
        gst_init(nullptr,nullptr); std::signal(SIGINT,stop);std::signal(SIGTERM,stop);
        Notifier notifier(smoke?"":env("FEISHU_WEBHOOK_URL"),env("FEISHU_WEBHOOK_SECRET"));
        if(!smoke&&env("FEISHU_WEBHOOK_URL").empty()) std::cerr<<"Webhook unset; local alerts only\n";
        face::Presence presence(c.confirm,c.absence,c.cooldown);
        if(smoke) return run_pipeline(c,presence,notifier,true)?0:1;
        auto delay=c.initial;
        while(!stopping) {
            auto started=seconds();
            run_pipeline(c,presence,notifier,false);
            presence.disconnect();
            if(stopping) break;
            if(seconds()-started>60) delay=c.initial;
            std::cerr<<"reconnecting in "<<delay<<" seconds\n";
            auto until=seconds()+delay;
            while(!stopping&&seconds()<until) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            delay=std::min(delay*2,c.maximum);
        }
        return 0;
    } catch(const std::exception& e) {std::cerr<<"fatal: "<<e.what()<<'\n';return 2;}
}
