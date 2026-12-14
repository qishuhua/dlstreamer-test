#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace workstation {
using Ms = std::int64_t;
struct Point { double x, y; };
struct Box { double x, y, w, h, score; int track = 0; };
struct Seat { std::string id; std::vector<Point> polygon; };
struct Config {
    std::vector<Seat> seats;
    Ms leave_ms = 5000, return_ms = 2000, phone_ms = 3000;
    bool torso_anchor = false;
};
struct Stamp { Ms steady, wall; };
struct Event {
    std::string seat, type, status;
    Ms start, end = 0, duration = 0;
};
struct View {
    std::string id, presence, phone;
    Ms away_ms = 0;
    int track = 0;
};

inline double cross(Point a, Point b, Point c) {
    return (b.x-a.x)*(c.y-a.y) - (b.y-a.y)*(c.x-a.x);
}
inline bool on_segment(Point a, Point b, Point p) {
    constexpr double eps = 1e-9;
    return std::abs(cross(a,b,p))<=eps &&
        p.x>=std::min(a.x,b.x)-eps && p.x<=std::max(a.x,b.x)+eps &&
        p.y>=std::min(a.y,b.y)-eps && p.y<=std::max(a.y,b.y)+eps;
}
inline bool edges_intersect(Point a, Point b, Point c, Point d) {
    return (cross(a,b,c)*cross(a,b,d)<0 && cross(c,d,a)*cross(c,d,b)<0) ||
        on_segment(a,b,c) || on_segment(a,b,d) || on_segment(c,d,a) || on_segment(c,d,b);
}
inline bool valid_polygon(const std::vector<Point>& poly) {
    if(poly.size()<3 || poly.size()>24) return false;
    for(auto p:poly)
        if(!std::isfinite(p.x)||!std::isfinite(p.y)||p.x<0||p.x>1||p.y<0||p.y>1) return false;
    double area=0;
    for(size_t i=0,n=poly.size();i<n;++i) {
        auto a=poly[i], b=poly[(i+1)%n];
        if(std::hypot(a.x-b.x,a.y-b.y)<1e-5) return false;
        area+=a.x*b.y-b.x*a.y;
        for(size_t j=i+2;j<n;++j) {
            if(i==0&&j+1==n) continue;
            if(edges_intersect(a,b,poly[j],poly[(j+1)%n])) return false;
        }
    }
    return std::abs(area)>0.00005;
}
inline bool inside(const std::vector<Point>& p, Point q) {
    if(p.size()<3) return false;
    bool found=false;
    for(size_t i=0,j=p.size()-1;i<p.size();j=i++) {
        auto a=p[i], b=p[j];
        if(on_segment(a,b,q)) return true;
        if((a.y>q.y)!=(b.y>q.y) && q.x<(b.x-a.x)*(q.y-a.y)/(b.y-a.y)+a.x) found=!found;
    }
    return found;
}
inline bool good_box(const Box& b) {
    return std::isfinite(b.x)&&std::isfinite(b.y)&&std::isfinite(b.w)&&std::isfinite(b.h)&&
        std::isfinite(b.score)&&b.w>0&&b.h>0;
}

class Engine {
    enum class Presence { unknown, vacant, occupied, away };
    struct SeatState {
        Presence presence=Presence::unknown;
        std::optional<Stamp> candidate, absence, phone_candidate, phone_event;
        bool uncertain=false, phone_detected=false;
        int track=0, phone_track=0;
    };
    Config config_;
    std::vector<SeatState> states_;
    std::optional<Stamp> last_;
    bool online_=false;

    static Event event(const Seat& seat,const char* type,Stamp start,std::optional<Stamp> end,const char* status) {
        return {seat.id,type,status,start.wall,end?end->wall:0,
                end?std::max<Ms>(0,end->steady-start.steady):0};
    }
    static void clear_phone(SeatState& s,const Seat& seat,std::vector<Event>& events,Stamp at,const char* status) {
        if(s.phone_event) events.push_back(event(seat,"suspected_phone_use",*s.phone_event,at,status));
        s.phone_event.reset(); s.phone_candidate.reset(); s.phone_track=0;
    }
public:
    explicit Engine(Config cfg):config_(std::move(cfg)),states_(config_.seats.size()) {}
    bool online() const { return online_; }
    std::vector<Event> interrupt() {
        std::vector<Event> out;
        if(last_) for(size_t i=0;i<states_.size();++i) {
            auto& s=states_[i];
            auto& seat=config_.seats[i];
            if(s.absence) out.push_back(event(seat,"away",*s.absence,*last_,"interrupted"));
            clear_phone(s,seat,out,*last_,"interrupted");
        }
        states_.assign(config_.seats.size(),SeatState{});
        online_=false; last_.reset();
        return out;
    }
    std::vector<Event> update(const std::vector<Box>& people,const std::vector<Box>& phones,Stamp at) {
        std::vector<Event> out;
        if(last_ && at.steady<=last_->steady) return out;
        if(last_ && at.steady-last_->steady>1500) out=interrupt();
        last_=at; online_=true;
        const auto count=config_.seats.size();
        std::vector<const Box*> assigned(count,nullptr);
        std::vector<bool> unclear(count,false);
        for(const auto& p:people) {
            if(!good_box(p)) continue;
            std::vector<size_t> hits;
            const Point anchor{p.x+p.w*.5,std::min(1.,p.y+p.h*(config_.torso_anchor?.55:.96))};
            for(size_t i=0;i<count;++i) if(inside(config_.seats[i].polygon,anchor)) hits.push_back(i);
            if(hits.size()>1 || p.track<=0) {
                for(auto i:hits) unclear[i]=true;
            } else if(hits.size()==1) {
                auto i=hits[0];
                if(assigned[i]) unclear[i]=true;
                assigned[i]=&p;
            }
        }
        std::vector<bool> phone_seen(count,false), candidate(count,false);
        for(const auto& p:phones) {
            if(!good_box(p)||p.score<.45) continue;
            const Point c{p.x+p.w*.5,p.y+p.h*.5};
            std::vector<size_t> bodies;
            for(size_t i=0;i<count;++i) {
                phone_seen[i]=phone_seen[i]||inside(config_.seats[i].polygon,c);
                const auto* b=assigned[i];
                if(!b||unclear[i]) continue;
                const auto x=(c.x-b->x)/b->w, y=(c.y-b->y)/b->h;
                if(x>=.12&&x<=.88&&y>=.25&&y<=.77&&p.w<b->w*.55&&p.h<b->h*.45)
                    bodies.push_back(i);
            }
            if(bodies.size()==1) candidate[bodies[0]]=true;
        }
        for(size_t i=0;i<count;++i) {
            auto& s=states_[i];
            const auto& seat=config_.seats[i];
            s.track=0; s.phone_detected=phone_seen[i]||candidate[i]; s.uncertain=unclear[i];
            if(unclear[i]) {
                s.candidate.reset();
                if(s.absence) {
                    out.push_back(event(seat,"away",*s.absence,at,"interrupted"));
                    s.absence.reset(); s.presence=Presence::unknown;
                }
                clear_phone(s,seat,out,at,"interrupted");
                continue;
            }
            const auto* person=assigned[i];
            if(person) {
                s.track=person->track;
                if(s.presence!=Presence::occupied) {
                    if(!s.candidate) s.candidate=at;
                    if(at.steady-s.candidate->steady>=config_.return_ms) {
                        if(s.absence) {
                            out.push_back(event(seat,"away",*s.absence,*s.candidate,"closed"));
                            s.absence.reset();
                        }
                        s.presence=Presence::occupied; s.candidate.reset();
                    }
                } else s.candidate.reset();
            } else if(s.presence==Presence::occupied) {
                if(!s.candidate) s.candidate=at;
                if(at.steady-s.candidate->steady>=config_.leave_ms) {
                    s.absence=s.candidate; s.candidate.reset(); s.presence=Presence::away;
                    out.push_back(event(seat,"away",*s.absence,std::nullopt,"active"));
                }
            } else {
                s.candidate.reset();
                if(s.presence==Presence::unknown) s.presence=Presence::vacant;
            }
            if(candidate[i]&&person&&s.presence==Presence::occupied) {
                if(s.phone_track!=s.track) clear_phone(s,seat,out,at,"interrupted");
                s.phone_track=s.track;
                if(!s.phone_candidate) s.phone_candidate=at;
                if(!s.phone_event&&at.steady-s.phone_candidate->steady>=config_.phone_ms) {
                    s.phone_event=s.phone_candidate;
                    out.push_back(event(seat,"suspected_phone_use",*s.phone_event,std::nullopt,"active"));
                }
            } else clear_phone(s,seat,out,at,"closed");
        }
        return out;
    }
    std::vector<View> view() const {
        std::vector<View> out;
        for(size_t i=0;i<states_.size();++i) {
            const auto& s=states_[i];
            View v{config_.seats[i].id,"unknown","none",0,s.track};
            if(online_&&!s.uncertain) {
                switch(s.presence) {
                    case Presence::occupied:v.presence="occupied";break;
                    case Presence::vacant:v.presence="vacant";break;
                    case Presence::away:v.presence="away";break;
                    case Presence::unknown:break;
                }
                if(s.absence&&last_) v.away_ms=std::max<Ms>(0,last_->steady-s.absence->steady);
                if(s.phone_event) v.phone="suspected_use";
                else if(s.phone_candidate) v.phone="near_person";
                else if(s.phone_detected) v.phone="detected";
            }
            out.push_back(std::move(v));
        }
        return out;
    }
};
}
