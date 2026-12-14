#include <cmath>
#include <iostream>
#include <jsonui/sprite.hpp>
using namespace jsonui;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            std::cerr << __LINE__ << ": " #x "\n";                                                           \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

int main() {
    control c;
    c.bounds = {0, 0, 100, 50};
    c.clip = c.bounds;
    c.alpha = 1;
    c.properties = value::MakeObject();
    c.property_bag = value::MakeObject();
    texture_asset t;
    t.width = t.height = 16;
    auto q = sprite_geometry(c, t);
    CHECK(q.size() == 1 && q[0].destination.x == 25 && q[0].destination.width == 50);
    c.properties.Set("keep_ratio", value(false));
    q = sprite_geometry(c, t);
    CHECK(q.size() == 1 && q[0].destination.width == 100);
    c.properties.Set("clip_direction", value("right"));
    c.properties.Set("clip_ratio", value(.5));
    q = sprite_geometry(c, t);
    CHECK(q.size() == 1 && q[0].destination.width == 50 && q[0].source.width == 8);
    c.properties.Erase("clip_ratio");
    c.properties.Set("nineslice_size", value(4));
    q = sprite_geometry(c, t);
    CHECK(q.size() == 9);
    float area = 0;
    for (auto& p : q)
        area += p.destination.width * p.destination.height;
    CHECK(area == 5000);
    c.properties.Erase("nineslice_size");
    c.properties.Set("tiled", value(true));
    q = sprite_geometry(c, t);
    CHECK(q.size() == 28);
    area = 0;
    for (auto& p : q)
        area += p.destination.width * p.destination.height;
    CHECK(area == 5000);
    c.clip = {0, 0, 0, 0};
    CHECK(sprite_geometry(c, t).empty());
    std::cout << "8 sprite geometry checks\n";
}
