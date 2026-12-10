#pragma once
#include "core.hpp"
#include <array>
#include <map>
#include <stdexcept>
namespace identity {
constexpr size_t dimension=256;
using Vector=std::array<float,dimension>;
inline Vector normalized(const face::Json& data) {
    if(!data.is_array()||data.size()!=dimension) {
        throw std::runtime_error("invalid embedding dimension");
    }
    Vector v{};
    double norm=0;
    for(size_t i=0;i<dimension;++i) {
        if(!data[i].is_number()) {
            throw std::runtime_error("invalid embedding value");
        }
        double x=data[i].get<double>();
        if(!std::isfinite(x)||std::abs(x)>1e20) {
            throw std::runtime_error("invalid embedding value");
        }
        v[i]=static_cast<float>(x);
        norm+=x*x;
    }
    if(norm<1e-12||!std::isfinite(norm)) {
        throw std::runtime_error("zero embedding");
    }
    norm=std::sqrt(norm);
    for(auto& x:v) {
        x=static_cast<float>(x/norm);
    }
    return v;
}
struct Frame {
    size_t faces=0;
    std::vector<Vector> embeddings;
};
inline Frame extract(const face::Json& j,double threshold) {
    Frame f;
    if(!j.is_object()) {
        throw std::runtime_error("invalid metadata");
    }
    auto visit=[&](auto&& self,const face::Json& frame)->void {
        if(!frame.is_object()) {
            return;
        }
        if(frame.contains("streams")&&frame["streams"].is_array()) {
            for(const auto& s:frame["streams"]) {
                self(self,s);
            }
        }
        if(!frame.contains("objects")||!frame["objects"].is_array()) {
            return;
        }
        for(const auto& o:frame["objects"]) {
            if(!o.is_object()) {
                continue;
            }
            const auto& d=o.contains("detection")&&o["detection"].is_object()?o["detection"]:o;
            auto label=d.value("label",o.value("roi_type",std::string("")));
            if(!label.empty()&&label!="face") {
                continue;
            }
            if(d.contains("label_id")&&d["label_id"]==0) {
                continue;
            }
            if(!d.contains("confidence")||!d["confidence"].is_number()) {
                continue;
            }
            double conf=d["confidence"].get<double>();
            if(!std::isfinite(conf)||conf<threshold||conf>1) {
                continue;
            }
            ++f.faces;
            if(!o.contains("tensors")||!o["tensors"].is_array()) {
                continue;
            }
            for(const auto& t:o["tensors"]) {
                if(!t.is_object()) {
                    continue;
                }
                // DLStreamer >=2026.2 no longer emits model_name/format on classify
                // tensors; identify the 256-dim reid embedding by its data length.
                auto data=t.find("data");
                bool embedding_size=data!=t.end()&&data->is_array()&&data->size()==dimension;
                if(!embedding_size) {
                    continue;
                }
                try {
                    f.embeddings.push_back(normalized(*data));
                    break;
                } catch(const std::exception&) {
                }
            }
        }
    };
    visit(visit,j);
    return f;
}
struct Person {
    std::string name;
    std::vector<Vector> templates;
};
using Gallery=std::map<std::string,Person>;
struct Match {
    std::string id;
    double score;
};
inline double cosine(const Vector& a,const Vector& b) {
    double s=0;
    for(size_t i=0;i<dimension;++i) {
        s+=static_cast<double>(a[i])*b[i];
    }
    return std::clamp(s,-1.0,1.0);
}
inline std::optional<Match> match(const Gallery& gallery,const Vector& query,double threshold,double margin) {
    double best=-2;
    double second=-2;
    std::string id;
    for(const auto& entry:gallery) {
        double score=-2;
        for(const auto& v:entry.second.templates) {
            score=std::max(score,cosine(query,v));
        }
        if(score>best) {
            second=best;
            best=score;
            id=entry.first;
        } else {
            second=std::max(second,score);
        }
    }
    if(id.empty()||best<threshold||(second>=-1&&(best==second||best-second<margin))) {
        return {};
    }
    return Match{id,best};
}
inline std::vector<face::Detection> target_matches(const Gallery& gallery,const Frame& frame,const std::string& target,double threshold,double margin) {
    std::vector<face::Detection> out;
    for(const auto& v:frame.embeddings) {
        auto m=match(gallery,v,threshold,margin);
        if(m&&m->id==target) {
            out.push_back({m->score});
        }
    }
    return out;
}
}
