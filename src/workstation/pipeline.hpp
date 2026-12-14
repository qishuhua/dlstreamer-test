#pragma once
#include "metadata.hpp"
#include "service.hpp"
#include "tracking.hpp"
#include <gst/app/gstappsink.h>
#include <gst/gst.h>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <thread>

namespace workstation {
struct ElementUnref {void operator()(GstElement* obj)const{if(obj)gst_object_unref(obj);}};
using Element=std::unique_ptr<GstElement,ElementUnref>;
inline Element element(GstElement* pipe,const char* name){
    Element e(gst_bin_get_by_name(GST_BIN(pipe),name));
    if(!e) throw std::runtime_error("管线缺少必要组件");
    return e;
}
struct GvaJsonMeta {GstMeta meta;gchar* message;};
inline std::optional<Detections> sample_detections(GstSample* sample){
    auto* buffer=gst_sample_get_buffer(sample);
    const GType api=g_type_from_name("GstGVAJSONMetaAPI");
    auto* meta=buffer&&api?gst_buffer_get_meta(buffer,api):nullptr;
    auto* caps=gst_sample_get_caps(sample);
    if(!meta||meta->info->size<sizeof(GvaJsonMeta)||!caps||gst_caps_is_empty(caps)) return std::nullopt;
    const char* message=reinterpret_cast<GvaJsonMeta*>(meta)->message;
    int w=0,h=0;
    auto* format=gst_caps_get_structure(caps,0);
    if(!message||!gst_structure_get_int(format,"width",&w)||!gst_structure_get_int(format,"height",&h)) return std::nullopt;
    try{return parse_detections(json::parse(message),w,h);}catch(const json::exception&){return std::nullopt;}
}
inline void source_setup(GstElement*,GstElement* source,gpointer){
    if(g_object_class_find_property(G_OBJECT_GET_CLASS(source),"latency")) g_object_set(source,"latency",200u,nullptr);
    if(g_object_class_find_property(G_OBJECT_GET_CLASS(source),"tcp-timeout")) g_object_set(source,"tcp-timeout",static_cast<guint64>(5000000),nullptr);
    if(g_object_class_find_property(G_OBJECT_GET_CLASS(source),"protocols")) gst_util_set_object_arg(G_OBJECT(source),"protocols","tcp");
}
inline void live_pipeline(Service& service,const Source& cfg,const std::function<bool()>& stopping){
    const auto model=env("WORKSTATION_MODEL","/models/yolo11n.xml");
    const auto device=env("WORKSTATION_DEVICE","CPU");
    if(device!="CPU"&&device!="GPU"&&device.rfind("GPU.",0)!=0) throw std::runtime_error("推理设备配置无效");
    if(!std::ifstream(model).good()) throw std::runtime_error("未找到模型 IR。请挂载 YOLO 检测模型的 XML/BIN");
    // One decoded and sampled stream feeds both inference and the RAM-only preview.
    const char* desc=
        "uridecodebin name=input expose-all-streams=false caps=video/x-raw ! "
        "queue max-size-buffers=3 max-size-bytes=0 max-size-time=0 leaky=downstream ! "
        "videoconvert ! videorate drop-only=true max-rate=5 ! "
        "video/x-raw,format=BGR ! tee name=fan "
        "fan. ! queue max-size-buffers=2 max-size-bytes=0 max-size-time=0 leaky=downstream ! "
        "gvadetect name=detector ! gvametaconvert format=json add-empty-results=true ! "
        "appsink name=metadata sync=false max-buffers=2 drop=true wait-on-eos=false "
        "fan. ! queue max-size-buffers=1 max-size-bytes=0 max-size-time=0 leaky=downstream ! "
        "videorate drop-only=true max-rate=2 ! videoscale ! videoconvert ! "
        "video/x-raw,width=640,pixel-aspect-ratio=1/1 ! jpegenc quality=70 ! "
        "appsink name=preview sync=false max-buffers=1 drop=true wait-on-eos=false";
    GError* error=nullptr;
    Element pipe(gst_parse_launch(desc,&error));
    if(error){g_error_free(error);throw std::runtime_error("缺少管线组件，请使用项目 DL Streamer 镜像");}
    if(!pipe) throw std::runtime_error("无法创建视频管线");
    auto input=element(pipe.get(),"input");
    g_signal_connect(input.get(),"source-setup",G_CALLBACK(source_setup),nullptr);
    g_object_set(input.get(),"uri",cfg.url.c_str(),nullptr);
    auto detector=element(pipe.get(),"detector");
    g_object_set(detector.get(),"model",model.c_str(),"device",device.c_str(),
                 "threshold",.12,"batch-size",1u,"inference-interval",1u,nullptr);
    gst_util_set_object_arg(G_OBJECT(detector.get()),"pre-process-backend","opencv");
    const auto proc=env("WORKSTATION_MODEL_PROC");
    if(!proc.empty()) g_object_set(detector.get(),"model-proc",proc.c_str(),nullptr);
    auto metadata=element(pipe.get(),"metadata"),preview=element(pipe.get(),"preview");
    std::unique_ptr<GstBus,decltype(&gst_object_unref)> bus(gst_element_get_bus(pipe.get()),gst_object_unref);
    struct Reset {GstElement* p;~Reset(){gst_element_set_state(p,GST_STATE_NULL);}} reset{pipe.get()};
    if(gst_element_set_state(pipe.get(),GST_STATE_PLAYING)==GST_STATE_CHANGE_FAILURE) throw std::runtime_error("无法启动摄像头或检测模型");
    auto tracker=std::make_unique<BYTETracker>(5,30);
    auto latest=now().steady;
    bool received=false;
    while(!stopping()&&service.source().generation==cfg.generation){
        std::unique_ptr<GstMessage,decltype(&gst_message_unref)> msg(
            gst_bus_pop_filtered(bus.get(),static_cast<GstMessageType>(GST_MESSAGE_ERROR|GST_MESSAGE_EOS)),gst_message_unref);
        if(msg) throw std::runtime_error("摄像头断流或推理管线出错（不输出设备地址）");
        std::unique_ptr<GstSample,decltype(&gst_sample_unref)> sample(
            gst_app_sink_try_pull_sample(GST_APP_SINK(metadata.get()),200*GST_MSECOND),gst_sample_unref);
        auto at=now();
        if(sample) if(const auto d=sample_detections(sample.get())){
            if(received&&at.steady-latest>1500) tracker=std::make_unique<BYTETracker>(5,30);
            service.frame(cfg.generation,track_people(*tracker,d->people),d->phones,at);
            latest=at.steady;received=true;
        }
        if(received&&at.steady-latest>1500) service.interrupt(cfg.generation,"offline");
        if(at.steady-latest>(received?3000:15000)) throw std::runtime_error("未收到有效推理帧");
        if(received&&at.steady-latest<=1500){
            std::unique_ptr<GstSample,decltype(&gst_sample_unref)> thumb(
                gst_app_sink_try_pull_sample(GST_APP_SINK(preview.get()),0),gst_sample_unref);
            if(thumb){
                GstMapInfo map{};
                auto* b=gst_sample_get_buffer(thumb.get());
                if(b&&gst_buffer_map(b,&map,GST_MAP_READ)){
                    if(map.size<=2*1024*1024) service.preview(cfg.generation,std::string(reinterpret_cast<char*>(map.data),map.size));
                    gst_buffer_unmap(b,&map);
                }
            }
        }
    }
}
}
