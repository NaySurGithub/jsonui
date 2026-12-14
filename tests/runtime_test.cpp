#include <jsonui/jsonui.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <unordered_set>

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
const control& find(const frame& scene, std::string_view name, int index = -2) {
    const auto it = std::ranges::find_if(scene.controls, [&](const auto& node) {
        return node.id == name && (index == -2 || node.index == index);
    });
    if (it == scene.controls.end())
        throw std::runtime_error("missing control: " + std::string(name));
    return *it;
}

double number(const control& node, std::string_view key) {
    const auto* property = node.property_bag.Find(key);
    return property ? property->NumberOr(-9999) : -9999;
}

std::vector<std::string> paths(const frame& scene, std::string_view name) {
    std::vector<std::string> result;
    for (const auto& node : scene.controls)
        if (node.id == name)
            result.push_back(node.path);
    return result;
}
}

int main() {
    const auto dir =
        fs::temp_directory_path() /
        ("jsonui-runtime-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    struct cleanup {
        fs::path path;

        ~cleanup() {
            std::error_code error;
            fs::remove_all(path, error);
        }
    } guard{dir};

    fs::create_directories(dir);
    std::ofstream(dir / "runtime.json") << R"JSON({
      "namespace":"runtime",
      "row":{"type":"panel","size":[40,12],"property_bag":{"#local":0},"bindings":[
        {"binding_type":"collection","binding_collection_name":"rows","binding_name":"#amount","binding_name_override":"#frozen","binding_condition":"once"}],
        "controls":[{"nested":{"type":"toggle","size":[10,10],"property_bag":{"#toggle_state":false}}}]},
      "factory_item":{"type":"panel","size":[20,10],"controls":[{"factory_toggle":{"type":"toggle","size":[10,10],"property_bag":{"#local":0}}}]},
      "animated":{"type":"screen","anims":[{"anim_type":"alpha","from":"#start","to":"(#end / 2)","duration":1,"play_event":"start","resettable":true}],"bindings":[{"binding_name":"#start"},{"binding_name":"#end"}]},
      "main":{"type":"screen","controls":[
        {"parent":{"type":"panel","visible":"#shown","bindings":[{"binding_name":"#shown"}],"controls":[
          {"child":{"type":"panel","property_bag":{"#local":0,"#local_alias":"#local","#alias":"#later","#later":"(#current + 1)","#cycle_a":"#cycle_b","#cycle_b":"#cycle_a"},"bindings":[
            {"binding_name":"#sample","binding_name_override":"#current"},
            {"binding_name":"#sample","binding_name_override":"#once","binding_condition":"once"},
            {"binding_name":"#sample","binding_name_override":"#transition","binding_condition":"visibility_changed"},
            {"binding_name":"#sample","binding_name_override":"#on_enter","binding_condition":"visible"}]}}]}},
        {"grid":{"type":"grid","grid_dimensions":[1,3],"collection_name":"rows","grid_item_template":"runtime.row"}},
        {"factory":{"type":"panel","factory":{"name":"things","control_ids":{"a":"runtime.factory_item","b":"runtime.factory_item"}}}}
      ]}
    })JSON";
    context ctx;
    CHECK(ctx.load_ui_directories({dir}));
    auto screen = ctx.create<"runtime.main">();
    screen.set<"#shown">(true);
    screen.set<"#sample">(10);
    const extent view{320, 180};
    auto scene = [&]() -> const frame& {
        return screen.layout(view);
    };
    CHECK(number(find(scene(), "child"), "#alias") == 11);
    CHECK(number(find(scene(), "child"), "#once") == 10);
    CHECK(number(find(scene(), "child"), "#on_enter") == 10);
    auto childPath = find(scene(), "child").path;
    screen.set_control_property(childPath, "#local", value(42));
    screen.set<"#shown">(false);
    screen.set<"#sample">(20);
    CHECK(paths(scene(), "child").empty());
    screen.set<"#sample">(30);
    screen.set<"#shown">(true);
    CHECK(number(find(scene(), "child"), "#once") == 10);
    CHECK(number(find(scene(), "child"), "#on_enter") == 30);
    CHECK(number(find(scene(), "child"), "#transition") == 30);
    CHECK(number(find(scene(), "child"), "#local") == 42);
    CHECK(number(find(scene(), "child"), "#local_alias") == 42);
    CHECK(number(find(scene(), "child"), "#alias") == 31);
    CHECK(screen.unset("#sample"));
    CHECK(number(find(scene(), "child"), "#current") == 30);
    CHECK(number(find(scene(), "child"), "#alias") == 31);
    CHECK(!screen.unset("#sample"));

    auto row = [](std::string id, int amount) {
        return collection_row{std::move(id), {{"#amount", value(amount)}}};
    };
    screen.set_collection_rows("rows", {row("alpha", 1), row("beta", 2)});
    const auto alpha = find(scene(), "row", 0).path;
    const auto beta = find(scene(), "row", 1).path;
    CHECK(alpha != beta);
    screen.set_control_property(alpha, "#local", value(77));
    screen.set_collection_rows("rows", {row("beta", 20), row("alpha", 10)});
    CHECK(find(scene(), "row", 0).path == beta);
    CHECK(find(scene(), "row", 1).path == alpha);
    CHECK(number(find(scene(), "row", 1), "#local") == 77);
    CHECK(number(find(scene(), "row", 1), "#frozen") == 1);
    screen.set_collection_rows("rows", {row("beta", 21)});
    scene();
    screen.set_collection_rows("rows", {row("beta", 22), row("alpha", 99)});
    CHECK(number(find(scene(), "row", 1), "#local") == 0);
    CHECK(number(find(scene(), "row", 1), "#frozen") == 99);
    bool rejected = false;
    try {
        screen.set_collection_rows("rows", {row("dup", 1), row("dup", 2)});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);

    auto item = [](std::string selector, std::string identity) {
        factory_item result;
        result.id = std::move(selector);
        result.identity = std::move(identity);
        return result;
    };
    screen.set_factory("things", {item("a", "first"), item("a", "second"), item("b", "first")});
    auto before = paths(scene(), "factory_toggle");
    CHECK(before.size() == 3);
    CHECK(std::unordered_set<std::string>(before.begin(), before.end()).size() == 3);
    screen.set_control_property(before[0], "#local", value(88));
    screen.set_factory("things", {item("b", "first"), item("a", "second"), item("a", "first")});
    const auto after = paths(scene(), "factory_toggle");
    CHECK(after == std::vector<std::string>({before[2], before[1], before[0]}));
    auto read_path = [&](std::string_view path) {
        const auto& current = scene();
        const auto it = std::ranges::find_if(current.controls, [&](const auto& n) {
            return n.path == path;
        });
        return it == current.controls.end() ? -1.0 : number(*it, "#local");
    };
    CHECK(read_path(before[0]) == 88);
    CHECK(read_path(before[1]) == 0);
    screen.set_factory("things", {item("a", "second")});
    scene();
    screen.set_factory("things", {item("a", "first"), item("a", "second")});
    CHECK(read_path(before[0]) == 0);
    auto animated = ctx.create<"runtime.animated">();
    animated.set<"#start">(0.2);
    animated.set<"#end">(1.6);
    animated.fire("start");
    const auto alpha_value = [&]() {
        return animated.layout(view).controls.front().alpha;
    };
    CHECK(std::abs(alpha_value() - 0.2f) < 0.001f);
    animated.update(0.5);
    CHECK(std::abs(alpha_value() - 0.5f) < 0.001f);
    animated.set<"#end">(1.0);
    animated.update(0.5);
    CHECK(std::abs(alpha_value() - 0.8f) < 0.001f);
    animated.fire("start");
    CHECK(std::abs(alpha_value() - 0.2f) < 0.001f);
    animated.update(1);
    CHECK(std::abs(alpha_value() - 0.5f) < 0.001f);
    std::cout << "Persistent defaults, missing bindings, hidden descendants, keyed rows, isolated factory "
                 "state and animation endpoints passed\n";
}
