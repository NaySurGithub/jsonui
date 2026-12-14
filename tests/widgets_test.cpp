#include <jsonui/jsonui.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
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

const control* find(const frame& scene, std::string_view id, int index = -2) {
    const auto it = std::ranges::find_if(scene.controls, [&](const auto& node) {
        return node.id == id && (index == -2 || index == node.index);
    });
    return it == scene.controls.end() ? nullptr : &*it;
}

const control& get(const frame& scene, std::string_view id, int index = -2) {
    const auto* node = find(scene, id, index);
    if (!node)
        throw std::runtime_error("missing test control: " + std::string(id));
    return *node;
}

bool close(double a, double b) {
    return std::abs(a - b) < 0.001;
}

double numeric(const control& node, std::string_view key) {
    const auto* result = node.property_bag.Find(key);
    return result ? result->NumberOr(-9999) : -9999;
}

bool checked(const control& node) {
    const auto* result = node.property_bag.Find("#toggle_state");
    return result && result->BoolOr(false);
}

}

int main() {
    const auto dir =
        fs::temp_directory_path() /
        ("jsonui-widgets-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    struct cleanup {
        fs::path path;

        ~cleanup() {
            std::error_code error;
            fs::remove_all(path, error);
        }
    } guard{dir};

    fs::create_directories(dir);
    std::ofstream(dir / "widgets.json") << R"JSON({
      "namespace": "widgets",
      "custom_slider": {
        "type": "slider",
        "size": [100, 16],
        "anchor_from": "top_left", "anchor_to": "top_left",
        "slider_steps": 5,
        "slider_box_control": "custom_handle",
        "background_control": "rail",
        "background_hover_control": "rail_hover",
        "progress_control": "fill",
        "slider_track_button": "button.volume",
        "slider_small_increase_button": "button.volume_up",
        "slider_small_decrease_button": "button.volume_down",
        "property_bag": {"#slider_value": 0},
        "controls": [
          {"rail": {"type":"image","texture":"rail","size":["100%",8]}},
          {"rail_hover": {"type":"image","visible":false,"texture":"rail_hover","size":["100%",8]}},
          {"fill": {"type":"image","texture":"fill","size":["100%",8]}},
          {"custom_handle": {"type":"slider_box","size":[10,16],"layer":2,
             "default_control":"rest", "hover_control":"lit", "locked_control":"locked",
             "controls":[
                {"rest":{"type":"image","texture":"rest","size":[10,16]}},
                {"lit":{"type":"image","visible":false,"texture":"lit","size":[10,16]}},
                {"locked":{"type":"image","visible":false,"texture":"locked","size":[10,16]}}
             ]}}
        ]
      },
      "main": {
        "type":"screen",
        "controls":[
          {"panel":{"type":"panel","size":[150,120],"anchor_from":"top_left","anchor_to":"top_left","offset":[20,10],"controls":[
            {"volume@widgets.custom_slider":{"offset":[5,5],"bindings":[{"binding_name":"#volume","binding_name_override":"#slider_value","binding_condition":"visible"}]}},
            {"readout":{"type":"label","text":"#number","size":[30,10],"anchor_from":"top_left","anchor_to":"top_left","offset":[0,24],
              "bindings":[{"binding_type":"view","source_control_name":"volume","source_property_name":"#slider_value","target_property_name":"#number"}]}},
            {"vertical":{"type":"slider","size":[14,80],"anchor_from":"top_left","anchor_to":"top_left","offset":[115,0],
              "slider_direction":"vertical","slider_steps":1,"slider_box_control":"knob","property_bag":{"#slider_value":0.25},"controls":[
              {"knob":{"type":"slider_box","size":[14,10]}}]}},
            {"edit":{"type":"edit_box","size":[80,12],"anchor_from":"top_left","anchor_to":"top_left","offset":[0,42],"max_length":4,
              "text_control":"display_text","property_bag":{"#property_field":"A"},"controls":[{"display_text":{"type":"label","text":"initial","size":[80,12]}}]}},
            {"switch":{"type":"toggle","size":[20,14],"anchor_from":"top_left","anchor_to":"top_left","offset":[0,60],
              "toggle_default_state":false,"checked_control":"on","unchecked_control":"off","controls":[{"on":{"type":"image","visible":false}},{"off":{"type":"image"}}]}},
            {"disabled@widgets.custom_slider":{"offset":[0,88],"enabled":false}}
          ]}}
        ]
      },
      "collections":{"type":"screen","controls":[{"list":{"type":"grid","size":[100,40],"grid_dimensions":[1,2],"collection_name":"rows","grid_item_template":"widgets.row"}}]},
      "row@widgets.custom_slider":{"bindings":[{"binding_type":"collection","binding_collection_name":"rows","binding_name":"#amount","binding_name_override":"#slider_value"}]},
      "scroll":{"type":"screen","controls":[{"scroller":{"type":"scroll_view","size":[100,100],"anchor_from":"top_left","anchor_to":"top_left","offset":[5,5],
          "scroll_view_port":"vp","scroll_content":"rows","scrollbar_track":"rail","scrollbar_box":"thumb","controls":[
          {"vp":{"type":"panel","size":[80,100],"anchor_from":"top_left","anchor_to":"top_left","controls":[{"rows":{"type":"panel","size":[80,250],"anchor_from":"top_left","anchor_to":"top_left","controls":[{"item":{"type":"button","size":[20,20],"anchor_from":"top_left","anchor_to":"top_left","offset":[0,160]}}]}}]}},
          {"rail":{"type":"scroll_track","size":[10,100],"anchor_from":"top_left","anchor_to":"top_left","offset":[90,0]}},
          {"thumb":{"type":"scrollbar_box","size":[10,100],"anchor_from":"top_left","anchor_to":"top_left","offset":[90,0]}}
        ]}}]}
    })JSON";
    context ctx;
    CHECK(ctx.load_ui_directories({dir}));
    auto ui = ctx.create("widgets.main");
    ui.set("#volume", 1);
    input_router router;
    const extent viewport{200, 150};
    const auto& initial = ui.layout(viewport);
    const auto& volume = get(initial, "volume");
    CHECK(close(volume.bounds.x, 25) && close(volume.bounds.y, 15));
    CHECK(close(volume.slider_start, 30) && close(volume.slider_end, 120));
    CHECK(close(volume.slider_thumb.x, 47.5));
    CHECK(numeric(volume, "#slider_value") == 1);
    CHECK(get(initial, "readout").text == "1");
    CHECK(close(get(initial, "fill").clip.width, 27.5));
    CHECK(find(initial, "rail_hover") == nullptr);
    ui.apply_input(router.move(initial, 1, 80, 20));
    const auto& hovered = ui.layout(viewport);
    CHECK(find(hovered, "rail_hover") && find(hovered, "lit"));
    auto press = router.press(hovered, 1, 97.5f, 20);
    CHECK(press.back().phase == input_phase::change && press.back().data.NumberOr(-1) == 3);
    CHECK(press.back().action == "button.volume");
    ui.apply_input(press);
    const auto& moved = ui.layout(viewport);
    CHECK(numeric(get(moved, "volume"), "#slider_value") == 3);
    CHECK(get(moved, "readout").text == "3");
    CHECK(close(get(moved, "volume").slider_thumb.x, 92.5));
    ui.apply_input(router.move(moved, 1, 400, 20));
    CHECK(numeric(get(ui.layout(viewport), "volume"), "#slider_value") == 4);
    ui.apply_input(router.release(ui.layout(viewport), 1, 400, 20));
    ui.apply_input(router.navigate(ui.layout(viewport), focus_direction::left));
    CHECK(numeric(get(ui.layout(viewport), "volume"), "#slider_value") == 3);
    ui.set("#volume", 2);
    CHECK(numeric(get(ui.layout(viewport), "volume"), "#slider_value") == 2);
    CHECK(get(ui.layout(viewport), "readout").text == "2");
    const auto& vertical = get(ui.layout(viewport), "vertical");
    CHECK(vertical.slider_vertical && close(vertical.slider_thumb.y, 27.5));
    ui.apply_input(router.press(ui.layout(viewport), 2, 140, 45));
    ui.apply_input(router.move(ui.layout(viewport), 2, 140, -100));
    CHECK(close(numeric(get(ui.layout(viewport), "vertical"), "#slider_value"), 0));
    ui.apply_input(router.release(ui.layout(viewport), 2, 140, 400));
    CHECK(close(numeric(get(ui.layout(viewport), "vertical"), "#slider_value"), 1));
    ui.apply_input(router.press(ui.layout(viewport), 3, 30, 55));
    ui.apply_input(router.release(ui.layout(viewport), 3, 30, 55));
    ui.apply_input(router.text(ui.layout(viewport), "\xC3\xA9"
                                                    "BCD"));
    CHECK(get(ui.layout(viewport), "display_text").text == "A\xC3\xA9"
                                                           "BC");
    ui.apply_input(router.backspace(ui.layout(viewport)));
    CHECK(get(ui.layout(viewport), "display_text").text == "A\xC3\xA9"
                                                           "B");
    ui.apply_input(router.press(ui.layout(viewport), 4, 30, 75));
    ui.apply_input(router.release(ui.layout(viewport), 4, 30, 75));
    CHECK(checked(get(ui.layout(viewport), "switch")) && find(ui.layout(viewport), "on"));
    CHECK(!find(ui.layout(viewport), "off"));
    CHECK(router.press(ui.layout(viewport), 5, 30, 105).empty());
    CHECK(numeric(get(ui.layout(viewport), "disabled"), "#slider_value") == 0);

    auto collection = ctx.create("widgets.collections");
    collection.set_collection("rows", {{{"#amount", value(1)}}, {{"#amount", value(3)}}});
    const auto& rows = collection.layout({100, 40});
    std::vector<const control*> sliders;
    for (const auto& node : rows.controls) {
        if (node.type == "slider")
            sliders.push_back(&node);
    }
    CHECK(sliders.size() == 2 && sliders[0]->index == 0 && sliders[1]->index == 1);
    CHECK(numeric(*sliders[0], "#slider_value") == 1 && numeric(*sliders[1], "#slider_value") == 3);
    const auto first_path = sliders[0]->path;
    const auto second_path = sliders[1]->path;
    const auto x = sliders[0]->slider_end - 0.1f;
    const auto y = sliders[0]->bounds.y + sliders[0]->bounds.height * .5f;
    input_router row_router;
    collection.apply_input(row_router.press(rows, 1, x, y));
    const auto& updated = collection.layout({100, 40});
    for (const auto& node : updated.controls) {
        if (node.path == first_path)
            CHECK(numeric(node, "#slider_value") == 4);
        if (node.path == second_path)
            CHECK(numeric(node, "#slider_value") == 3);
    }
    collection.set_collection("rows", {{{"#amount", value(0)}}, {{"#amount", value(2)}}});
    const auto& reset = collection.layout({100, 40});
    for (const auto& node : reset.controls) {
        if (node.path == first_path)
            CHECK(numeric(node, "#slider_value") == 0);
        if (node.path == second_path)
            CHECK(numeric(node, "#slider_value") == 2);
    }

    auto scroll = ctx.create("widgets.scroll");
    input_router scroll_router;
    const auto& before = scroll.layout({120, 120});
    CHECK(close(get(before, "scroller").scroll_range, 150));
    CHECK(close(get(before, "thumb").bounds.height, 40));
    CHECK(before.hit_test(10, 100)->id == "scroller");
    scroll.apply_input(scroll_router.scroll(before, 10, 10, 75));
    const auto& after = scroll.layout({120, 120});
    CHECK(close(get(after, "thumb").bounds.y, 35));
    CHECK(close(get(after, "rows").bounds.y, -70));
    CHECK(after.hit_test(10, 95)->id == "item");
    scroll.apply_input(scroll_router.press(after, 1, 100, 45));
    scroll.apply_input(scroll_router.move(scroll.layout({120, 120}), 1, 100, 200));
    CHECK(close(get(scroll.layout({120, 120}), "scroller").scroll_offset, 150));
    CHECK(close(get(scroll.layout({120, 120}), "thumb").bounds.y, 65));
    scroll.apply_input(scroll_router.release(scroll.layout({120, 120}), 1, 100, 200));
    scroll.apply_input(scroll_router.press(scroll.layout({120, 120}), 2, 100, 5));
    CHECK(close(get(scroll.layout({120, 120}), "scroller").scroll_offset, 0));
    std::cout << "Custom slider art, bindings, horizontal/vertical drag, collection isolation, text, toggle "
                 "and scrolling passed\n";
}
