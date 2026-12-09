#include "core.hpp"
#include "gallery.hpp"
#include <iostream>
#include <stdexcept>
static void check(bool ok) {
    if(!ok) {
        throw std::runtime_error("test failed");
    }
}
int main() {
    using namespace face;
    auto j=Json::parse(R"({"objects":[{"detection":{"label":"face","confidence":0.91}},{"label":"face","confidence":0.4},{"label":"person","confidence":0.99}]})");
    auto detections=parse(j,0.6);
    check(detections.size()==1);
    check(parse(Json::parse(R"({"objects":[]})"),0.6).empty());
    check(parse(Json::parse(R"({"streams":[{"objects":[{"detection":{"label_id":1,"confidence":0.9}}]}]})"),0.6).size()==1);
    Presence p(2,3,10);
    check(!p.update(detections,0));
    check(p.update(detections,1).has_value());
    check(!p.update(detections,2));
    check(!p.update({},3));
    check(!p.update({},6));
    check(!p.update(detections,7));
    check(!p.update(detections,8));
    check(p.update(detections,11).has_value());
    p.disconnect();
    check(!p.update(detections,100));
    {
        identity::Database db(":memory:");
        identity::Vector a{};
        identity::Vector b{};
        a[0]=1;
        b[1]=1;
        db.add("a","Alice",a);
        db.add("b","Bob",b);
        auto g=db.load();
        check(g.size()==2);
        check(identity::match(g,a,0.65,0.05)->id=="a");
        check(identity::match(g,b,0.65,0.05)->id=="b");
        identity::Vector mixed{};
        mixed[0]=mixed[1]=0.70710678f;
        check(!identity::match(g,mixed,0.65,0.05));
        auto meta=face::Json{{"objects",face::Json::array({{{"detection",{{"label","face"},{"confidence",0.9}}},{"tensors",face::Json::array({{{"model_name","face-reidentification-retail-0095"},{"data",a}}})}}})}};
        auto f=identity::extract(meta,0.6);
        check(f.faces==1&&f.embeddings.size()==1);
        check(identity::target_matches(g,f,"a",0.65,0.05).size()==1);
        check(identity::target_matches(g,f,"b",0.65,0.05).empty());
        db.remove("a");
        check(db.load().count("a")==0);
    }
    std::cout<<"core tests passed\n";
}
