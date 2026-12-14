#include <jsonui/jsonui.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace jsonui;
namespace fs = std::filesystem;

#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition)) {                                                                                  \
            std::cerr << "line " << __LINE__ << ": " #condition "\n";                                        \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

namespace {
const control& find(const frame& scene, std::string_view name) {
    const auto it = std::ranges::find_if(scene.controls, [&](const auto& node) {
        return node.id == name;
    });
    if (it == scene.controls.end())
        throw std::runtime_error("missing control: " + std::string(name));
    return *it;
}

bool near(double a, double b) {
    return std::abs(a - b) < 0.0001;
}
}

int main() {
    const auto dir =
        fs::temp_directory_path() /
        ("jsonui-animation-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    struct cleanup {
        fs::path path;

        ~cleanup() {
            std::error_code error;
            fs::remove_all(path, error);
        }
    } guard{dir};

    fs::create_directories(dir);
    std::ofstream(dir / "animation.json") << R"JSON({
      "namespace":"animation",
      "single":{"type":"screen","anims":{"anim_type":"alpha","from":0,"to":1,"easing":"IN_QUAD","start_event":"begin","end_event":"finish"}},
      "named":{"type":"screen","controls":[{"box":{"type":"panel","size":[10,10],"anims":{
        "opacity":{"anim_type":"alpha","from":0,"to":1,"duration":1},
        "move":{"anim_type":"offset","from":[0,0],"to":[10,0],"duration":1}
      }}}]},
      "chain":{"type":"screen","controls":[
        {"listener":{"type":"panel","anims":{"anim_type":"alpha","from":0,"to":1,"duration":1,"play_event":"handoff","start_event":"listen"}}},
        {"sender":{"type":"panel","anims":{"anim_type":"wait","duration":0.25,"start_event":"wait_start","end_event":"handoff","next":{"anim_type":"alpha","from":0,"to":1,"duration":1,"start_event":"fade_start","end_event":"fade_end"}}}}
      ]},
      "slow":{"type":"screen","disable_anim_fast_forward":true,"property_bag":{"#wait_duration_scaler":2},"anims":{"anim_type":"wait","duration":0.25,"end_event":"wait_end","next":{"anim_type":"alpha","from":0,"to":1,"duration":1,"start_event":"tail"}}},
      "gate":{"type":"screen","alpha":0.75,"anims":{"anim_type":"alpha","from":0,"to":1,"duration":1,"play_event":"play","reset_event":"reset","resettable":true,"start_event":"started","end_event":"ended","next":{"anim_type":"alpha","from":1,"to":0,"duration":1,"play_event":"tail"}}},
      "hidden":{"type":"screen","controls":[{"child":{"type":"panel","visible":"#show","bindings":[{"binding_name":"#show"}],"anims":{"anim_type":"alpha","from":0,"to":1,"duration":1,"start_event":"visible_start"}}}]},
      "precision":{"type":"screen","anims":{"anim_type":"alpha","from":0,"to":1,"duration":0.25,"end_event":"deadline"}},
      "row":{"type":"panel","size":[12,12],"bindings":[
        {"binding_type":"collection_details","binding_collection_name":"items","binding_collection_prefix":"row"},
        {"binding_type":"collection_details"},
        {"binding_type":"collection","binding_collection_name":"items","binding_name":"#amount","binding_condition":"none"}
      ]},
      "metadata":{"type":"screen","property_bag":{"#source":7},"controls":[
        {"unrelated":{"type":"panel","controls":[{"metadata":{"type":"panel","property_bag":{"#source":99}}}]}},
        {"nested":{"type":"panel","controls":[{"consumer":{"type":"panel","bindings":[{"binding_type":"view","source_control_name":"metadata","resolve_ancestor_scope":true,"source_property_name":"#source","target_property_name":"#read"}]}}]}},
        {"grid":{"type":"grid","grid_dimensions":[1,2],"collection_name":"items","grid_item_template":"animation.row"}}
      ]}
    })JSON";
    context ctx;
    CHECK(ctx.load_ui_directories({dir}));
    const extent viewport{320, 180};

    auto single = ctx.create<"animation.single">();
    CHECK(near(single.layout(viewport).controls.front().alpha, 0));
    auto notices = single.take_animation_notifications();
    CHECK(notices.events.size() == 1 && notices.events[0].name == "begin" && notices.events[0].time == 0);
    single.update(0.5);
    CHECK(near(single.layout(viewport).controls.front().alpha, 0.25));
    single.update(0.75);
    CHECK(near(single.layout(viewport).controls.front().alpha, 1));
    notices = single.take_animation_notifications();
    CHECK(notices.events.size() == 1 && notices.events[0].name == "finish" && notices.events[0].time == 1);
    CHECK(single.take_animation_notifications().events.empty());

    auto named = ctx.create<"animation.named">();
    const float x0 = find(named.layout(viewport), "box").bounds.x;
    named.update(0.5);
    const auto& box = find(named.layout(viewport), "box");
    CHECK(near(box.alpha, 0.5) && near(box.bounds.x - x0, 5));

    auto chain = ctx.create<"animation.chain">();
    chain.layout(viewport);
    chain.take_animation_notifications();
    chain.update(0.75);
    const auto& result = chain.layout(viewport);
    CHECK(near(find(result, "sender").alpha, 0.5));
    CHECK(near(find(result, "listener").alpha, 0.5));
    notices = chain.take_animation_notifications();
    CHECK(notices.events.size() == 3 && notices.dropped == 0);
    for (const auto& notice : notices.events)
        CHECK(near(notice.time, 0.25));
    CHECK(notices.events[0].name == "handoff" && notices.events[1].name == "fade_start" &&
          notices.events[2].name == "listen");
    CHECK(notices.events[2].control_path == find(result, "listener").path);
    chain.update(0.5);
    chain.layout(viewport);
    notices = chain.take_animation_notifications();
    CHECK(notices.events.size() == 1 && near(notices.events.front().time, 1.25));

    auto slow = ctx.create<"animation.slow">();
    slow.layout(viewport);
    slow.update(0.4);
    CHECK(near(slow.layout(viewport).controls.front().alpha, 1));
    slow.update(0.35);
    CHECK(near(slow.layout(viewport).controls.front().alpha, 0));
    notices = slow.take_animation_notifications();
    CHECK(notices.events.size() == 2 && near(notices.events[0].time, 0.5) &&
          near(notices.events[1].time, 0.75));
    slow.update(0.5);
    CHECK(near(slow.layout(viewport).controls.front().alpha, 0.5));

    auto gate = ctx.create<"animation.gate">();
    auto alpha = [&]() {
        return gate.layout(viewport).controls.front().alpha;
    };
    CHECK(near(alpha(), 0.75));
    gate.fire("play");
    CHECK(near(alpha(), 0));
    gate.update(0.5);
    CHECK(near(alpha(), 0.5));
    gate.fire("reset");
    CHECK(near(alpha(), 0.75));
    gate.update(1);
    CHECK(near(alpha(), 0.75));
    gate.fire("play");
    CHECK(near(alpha(), 0));
    gate.update(1);
    CHECK(near(alpha(), 1));
    gate.fire("tail");
    gate.layout(viewport);
    gate.update(0.25);
    CHECK(near(alpha(), 0.75));
    gate.fire("play");
    CHECK(near(alpha(), 0));

    auto hidden = ctx.create<"animation.hidden">();
    hidden.set<"#show">(true);
    hidden.layout(viewport);
    CHECK(hidden.take_animation_notifications().events.size() == 1);
    hidden.update(0.25);
    CHECK(near(find(hidden.layout(viewport), "child").alpha, 0.25));
    hidden.set<"#show">(false);
    CHECK(hidden.layout(viewport).controls.size() == 1);
    hidden.update(0.5);
    hidden.set<"#show">(true);
    CHECK(near(find(hidden.layout(viewport), "child").alpha, 0.75));
    CHECK(hidden.take_animation_notifications().events.empty());

    auto precision = ctx.create<"animation.precision">();
    precision.layout(viewport);
    const double early = std::nextafter(0.25, 0.0);
    precision.update(early);
    precision.layout(viewport);
    CHECK(precision.take_animation_notifications().events.empty());
    precision.update(0.25 - early);
    precision.layout(viewport);
    notices = precision.take_animation_notifications();
    CHECK(notices.events.size() == 1 && notices.events[0].time == 0.25);

    auto metadata = ctx.create<"animation.metadata">();
    metadata.set_collection("items", {{{"#amount", value(3)}}, {{"#amount", value(5)}}});
    const auto& scene = metadata.layout(viewport);
    CHECK(find(scene, "consumer").property_bag.Find("#read")->NumberOr(-1) == 7);
    int rows = 0;
    for (const auto& node : scene.controls) {
        if (node.id != "row")
            continue;
        CHECK(node.property_bag.Find("#row_collection_name")->StringOr("") == "items");
        CHECK(node.property_bag.Find("#row_collection_index")->NumberOr(-1) == rows);
        CHECK(node.property_bag.Find("#amount")->NumberOr(-1) == 3 + 2 * rows);
        const auto* all = node.property_bag.Find("#collections");
        CHECK(all && all->IsArray() && all->ArrayOrEmpty().size() == 1);
        CHECK(all->ArrayOrEmpty()[0].Find("collection_index")->NumberOr(-1) == rows);
        ++rows;
    }
    CHECK(rows == 2);
    std::cout << "Animation track forms, scheduled events, late frames, resets, hidden playheads, exact "
                 "deadlines and collection metadata passed\n";
}
