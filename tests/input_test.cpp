#include <iostream>
#include <jsonui/jsonui.hpp>
using namespace jsonui;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            std::cerr << __LINE__ << ": " #x "\n";                                                           \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

control make(std::string path, float x, float y, std::string type = "button") {
    control c;
    c.id = path;
    c.path = path;
    c.type = type;
    c.bounds = {x, y, 20, 20};
    c.clip = {0, 0, 100, 100};
    c.enabled = true;
    return c;
}

int main() {
    frame scene;
    scene.viewport = {100, 100};
    scene.controls = {make("root/a", 0, 0), make("root/b", 30, 0), make("root/c", 30, 30, "edit_box")};
    input_router router;
    CHECK(router.press(scene, 1, 5, 5).size() == 2);
    CHECK(router.focused() == "root/a");
    CHECK(router.press(scene, 2, 35, 5).size() == 3);
    auto release = router.release(scene, 1, 5, 5);
    CHECK(release.size() == 2 && release.back().phase == input_phase::activate);
    CHECK(router.release(scene, 2, 5, 5).size() == 1);
    CHECK(router.navigate(scene, focus_direction::down).size() == 2 && router.focused() == "root/c");
    CHECK(router.text(scene, "hello").front().text == "hello");
    CHECK(router.press(scene, 3, 35, 35).size() == 1);
    scene.controls.pop_back();
    auto removed = router.reconcile(scene);
    CHECK(removed.size() == 2 && router.focused().empty());
    CHECK(router.release(scene, 3, 35, 35).empty());
    std::cout << "10 input checks\n";
}
