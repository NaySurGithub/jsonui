#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <jsonui/detail/JsonUi.hpp>
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            std::cerr << "line " << __LINE__ << ": " #x "\n";                                                \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)
namespace fs = std::filesystem;

int main() {
    auto dir =
        fs::temp_directory_path() /
        ("jsonui-merge-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    struct cleanup {
        fs::path p;

        ~cleanup() {
            std::error_code e;
            fs::remove_all(p, e);
        }
    } guard{dir};

    fs::create_directories(dir / "base");
    fs::create_directories(dir / "overlay");
    std::ofstream(dir / "base/ui.json")
        << R"({"namespace":"demo","panel":{"type":"panel","controls":[{"one":{}},{"two":{}},{"three":{}}],"button_mappings":[{"from_button_id":"button.slot0"},{"from_button_id":"button.slot1"}]}})";
    std::ofstream(dir / "overlay/ui.json") << R"({"panel":{"modifications":[
        {"array_name":"controls","operation":"swap","where":{"control_name":"one"},"target":{"control_name":"three"}},
        {"array_name":"controls","operation":"move_before","where":{"control_name":"three"},"target":{"control_name":"two"}},
        {"array_name":"controls","operation":"insert_after","control_name":"one","value":[{"four":{}}]},
        {"array_name":"controls","operation":"move_front","value":[{"four":{}}]},
        {"array_name":"controls","operation":"replace","where":{"control_name":"three"},"value":{"five":{}}},
        {"array_name":"button_mappings","operation":"remove","where":{"from_button_id":"button.slot0"}}
    ]}})";
    jsonui::engine::UiLibrary lib;
    lib.SetRoots({(dir / "overlay").string(), (dir / "base").string()});
    CHECK(lib.Scan());
    auto* def = lib.Find("demo", "panel");
    CHECK(def);
    auto* controls = def->json->Find("controls");
    CHECK(controls && controls->ArrayOrEmpty().size() == 4);
    CHECK(controls->ArrayOrEmpty()[0].ObjectOrEmpty()[0].first == "four");
    CHECK(controls->ArrayOrEmpty()[1].ObjectOrEmpty()[0].first == "two");
    CHECK(controls->ArrayOrEmpty()[2].ObjectOrEmpty()[0].first == "five");
    CHECK(controls->ArrayOrEmpty()[3].ObjectOrEmpty()[0].first == "one");
    auto* buttons = def->json->Find("button_mappings");
    CHECK(buttons && buttons->ArrayOrEmpty().size() == 1);
    CHECK(buttons->ArrayOrEmpty()[0].Find("from_button_id")->StringOrEmpty() == "button.slot1");
    std::ofstream(dir / "base/_global_variables.json") << R"({"$host_value":42})";
    jsonui::engine::UiLibrary hosted;
    hosted.SetRoots({(dir / "overlay").string(), (dir / "base").string()});
    bool notified = false;
    hosted.SetGlobalsObserver([&](const auto& globals) {
        notified = globals.at("$host_value").NumberOr(0) == 42;
    });
    hosted.SetDefinitionFilter([](std::string_view, std::string_view, std::string_view name) {
        return name != "panel";
    });
    CHECK(hosted.Scan());
    hosted.GlobalVariables();
    CHECK(notified);
    CHECK(!hosted.Find("demo", "panel"));
    std::cout << "Legacy and modern modification selectors and host hooks passed\n";
}
