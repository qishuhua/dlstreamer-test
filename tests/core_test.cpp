#include "core.hpp"
#include <iostream>
#include <stdexcept>
static void check(bool ok) {if(!ok)throw std::runtime_error("test failed");}
int main() {
    using namespace face;
    auto j=Json::parse(R"({"objects":[{"detection":{"label":"face","confidence":0.91}},{"label":"face","confidence":0.4},{"label":"person","confidence":0.99}]})");
    auto detections=parse(j,0.6);
    check(detections.size()==1);
    check(parse(Json::parse(R"({"objects":[]})"),0.6).empty());
    check(parse(Json::parse(R"({"streams":[{"objects":[{"detection":{"label_id":1,"confidence":0.9}}]}]})"),0.6).size()==1);
    Presence p(2,3,10);
    check(!p.update(detections,0));check(p.update(detections,1).has_value());
    check(!p.update(detections,2));check(!p.update({},3));check(!p.update({},6));
    check(!p.update(detections,7));check(!p.update(detections,8));check(p.update(detections,11).has_value());
    p.disconnect();check(!p.update(detections,100));
    std::cout<<"core tests passed\n";
}
