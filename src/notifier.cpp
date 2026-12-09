#include "notifier.hpp"
#include <curl/curl.h>
#include <openssl/hmac.h>
#include <openssl/evp.h>
#include <nlohmann/json.hpp>
#include <chrono>
#include <ctime>
#include <iostream>
#include <utility>
#include <stdexcept>

static size_t receive(char* ptr,size_t size,size_t n,void* data) {
    auto& s=*static_cast<std::string*>(data);
    const size_t bytes=size*n;
    if (s.size()+bytes>65536) {
        return 0;
    }
    s.append(ptr,bytes);
    return bytes;
}
static std::string sign(const std::string& timestamp,const std::string& secret) {
    auto key=timestamp+"\n"+secret;
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned char encoded[2*EVP_MAX_MD_SIZE];
    unsigned len=0;
    if (!HMAC(EVP_sha256(),key.data(),static_cast<int>(key.size()),
              reinterpret_cast<const unsigned char*>(""),0,digest,&len)) {
        throw std::runtime_error("HMAC failed");
    }
    int n=EVP_EncodeBlock(encoded,digest,len);
    return std::string(reinterpret_cast<char*>(encoded),n);
}
Notifier::Notifier(std::string url,std::string secret):url_(std::move(url)),secret_(std::move(secret)) {
    if (!url_.empty()) {
        if (url_.rfind("https://",0)!=0) {
            throw std::runtime_error("Webhook must use HTTPS");
        }
        if (curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK) {
            throw std::runtime_error("curl init failed");
        }
        worker_=std::thread(&Notifier::run,this);
    }
}
Notifier::~Notifier() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_=true;
        queue_.clear();
    }
    cv_.notify_all();
    if(worker_.joinable()) {
        worker_.join();
        curl_global_cleanup();
    }
}
void Notifier::submit(std::string text) {
    if(url_.empty()) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if(queue_.size()>=32) {
            std::cerr<<"alert queue full; dropping event\n";
            return;
        }
        queue_.push_back(std::move(text));
    }
    cv_.notify_one();
}
void Notifier::run() {
    for(;;) {
        std::string text;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock,[&]{
                return stopping_||!queue_.empty();
            });
            if(stopping_) {
                return;
            }
            text=std::move(queue_.front());
            queue_.pop_front();
        }
        for(int i=0;i<3;++i) {
            bool ok=false;
            try {
                ok=send(text);
            } catch(const std::exception&) {
            }
            if(ok) {
                std::cerr<<"Feishu alert sent\n";
                break;
            }
            std::cerr<<"Feishu send failed, attempt "<<i+1<<"\n";
            if(i<2) {
                std::unique_lock<std::mutex> lock(mutex_);
                if(cv_.wait_for(lock,std::chrono::seconds(1<<i),[&]{
                    return stopping_;
                })) {
                    return;
                }
            }
        }
    }
}
bool Notifier::send(const std::string& text) {
    nlohmann::json j={{"msg_type","text"},{"content",{{"text",text}}}};
    if(!secret_.empty()) {
        auto ts=std::to_string(std::time(nullptr));
        j["timestamp"]=ts;
        j["sign"]=sign(ts,secret_);
    }
    auto body=j.dump();
    CURL* curl=curl_easy_init();
    if(!curl) {
        return false;
    }
    auto* headers=curl_slist_append(nullptr,"Content-Type: application/json");
    std::string response;
    curl_easy_setopt(curl,CURLOPT_URL,url_.c_str());
    curl_easy_setopt(curl,CURLOPT_HTTPHEADER,headers);
    curl_easy_setopt(curl,CURLOPT_POSTFIELDS,body.c_str());
    curl_easy_setopt(curl,CURLOPT_POSTFIELDSIZE,static_cast<long>(body.size()));
    curl_easy_setopt(curl,CURLOPT_CONNECTTIMEOUT_MS,3000L);
    curl_easy_setopt(curl,CURLOPT_TIMEOUT_MS,7000L);
    curl_easy_setopt(curl,CURLOPT_NOSIGNAL,1L);
    curl_easy_setopt(curl,CURLOPT_WRITEFUNCTION,receive);
    curl_easy_setopt(curl,CURLOPT_WRITEDATA,&response);
    auto rc=curl_easy_perform(curl);
    long status=0;
    curl_easy_getinfo(curl,CURLINFO_RESPONSE_CODE,&status);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    if(rc!=CURLE_OK||status<200||status>=300) {
        return false;
    }
    auto result=nlohmann::json::parse(response,nullptr,false);
    if(!result.is_object()) {
        return false;
    }
    auto code=result.value("code",result.value("StatusCode",nlohmann::json(nullptr)));
    return code==0||code=="0";
}
