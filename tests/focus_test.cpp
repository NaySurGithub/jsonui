#include <jsonui/jsonui.hpp>

#include <iostream>

using namespace jsonui;

#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition)) {                                                                                  \
            std::cerr << __LINE__ << ": " #condition "\n";                                                   \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

namespace {

control node(std::string path, rect bounds, std::string type = "button", std::size_t parent = no_control) {
    control result;
    result.id = path.substr(path.find_last_of('/') + 1);
    result.path = std::move(path);
    result.type = std::move(type);
    result.parent_index = parent;
    result.bounds = bounds;
    result.clip = {0, 0, 300, 200};
    result.properties = value::MakeObject();
    return result;
}

}

int main() {
    frame scene;
    scene.viewport = {300, 200};
    scene.controls.push_back(node("root", {0, 0, 300, 200}, "screen"));
    scene.controls.push_back(node("root/group", {0, 0, 100, 60}, "panel", 0));
    scene.controls.push_back(node("root/group/one", {0, 0, 20, 20}, "button", 1));
    scene.controls.push_back(node("root/group/two", {30, 0, 20, 20}, "button", 1));
    scene.controls.push_back(node("root/outside", {120, 0, 20, 20}, "button", 0));
    scene.controls[3].properties.Set("default_focus_precedence", value(4));
    input_router router;
    router.navigate(scene, focus_direction::next);
    CHECK(router.focused() == "root/group/two");
    scene.controls[1].properties.Set("focus_navigation_mode_right", value("contained"));
    CHECK(router.navigate(scene, focus_direction::right).empty());
    scene.controls[1].properties.Set("focus_wrap_enabled", value(true));
    router.navigate(scene, focus_direction::right);
    CHECK(router.focused() == "root/group/one");
    scene.controls[1].properties.Set("focus_navigation_mode_right", value("stop"));
    router.navigate(scene, focus_direction::right);
    CHECK(router.focused() == "root/group/two");
    CHECK(router.navigate(scene, focus_direction::right).empty());
    scene.controls[1].properties.Set("focus_navigation_mode_right", value("custom"));
    scene.controls[1].properties.Set("focus_container_custom_right", value("outside"));
    router.navigate(scene, focus_direction::right);
    CHECK(router.focused() == "root/outside");
    scene.controls[4].properties.Set("focus_change_left", value("one"));
    router.navigate(scene, focus_direction::left);
    CHECK(router.focused() == "root/group/one");
    scene.controls[2].properties.Set("focus_change_right", value("FOCUS_OVERRIDE_STOP"));
    CHECK(router.navigate(scene, focus_direction::right).empty());

    auto modal = node("root/modal", {200, 50, 100, 100}, "panel", 0);
    modal.layer = 100;
    modal.properties.Set("modal", value(true));
    scene.controls.push_back(std::move(modal));
    auto accept = node("root/modal/accept", {210, 60, 30, 20}, "button", 5);
    accept.layer = 101;
    scene.controls.push_back(std::move(accept));
    CHECK(scene.hit_test(5, 5) == nullptr);
    router.navigate(scene, focus_direction::next);
    CHECK(router.focused() == "root/modal/accept");
    CHECK(router.press(scene, 1, 5, 5).empty());
    CHECK(router.press(scene, 1, 215, 65).size() == 1);
    scene.controls.resize(5);
    auto released = router.reconcile(scene);
    CHECK(released.size() == 2 && router.focused().empty());
    CHECK(router.release(scene, 1, 215, 65).empty());
    std::cout << "Default focus, authored navigation, container boundaries, wrapping, modal input and "
                 "capture cancellation passed\n";
}
