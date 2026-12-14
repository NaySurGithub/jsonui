#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <jsonui/jsonui.hpp>
#include <stdexcept>
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            std::cerr << "line " << __LINE__ << ": " #x "\n";                                                \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

struct player {
    std::string name;
    int health;
};

template <> struct jsonui::binder<player> {
    static void bind(jsonui::binding_writer& w, const player& p) {
        w.set<"#name">(p.name);
        w.set<"#health">(p.health);
    }
};
namespace fs = std::filesystem;

int main() {
    auto dir = fs::temp_directory_path() /
               ("jsonui-api-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    struct cleanup {
        fs::path p;

        ~cleanup() {
            std::error_code e;
            fs::remove_all(p, e);
        }
    } guard{dir};

    fs::create_directories(dir / "base/ui");
    fs::create_directories(dir / "base/extra");
    fs::create_directories(dir / "overlay/ui");
    std::ofstream(dir / "base/ui/_ui_defs.json") << R"({"ui_defs":["extra/templates.ui","ui/screen.json"]})";
    std::ofstream(dir / "base/extra/templates.ui")
        << R"({"namespace":"demo","template":{"type":"label","text":"#name","anchor_from":"top_left","anchor_to":"top_left","size":[50,10],"bindings":[{"binding_name":"#name"}]}})";
    std::ofstream(dir / "base/ui/_global_variables.json") << R"({"$gap":3})";
    std::ofstream(dir / "base/ui/screen.json")
        << R"({"namespace":"demo","screen":{"type":"screen","controls":[{"label@demo.template":{"offset":["$gap",4]}},{"button":{"type":"button","size":[20,20],"layer":2,"anchor_from":"top_left","anchor_to":"top_left"}}]},})";
    std::ofstream(dir / "base/ui/unlisted.json") << R"({"namespace":"unlisted","screen":{"type":"screen"}})";
    std::ofstream(dir / "overlay/ui/_ui_defs.json") << R"({"ui_defs":[]})";
    std::ofstream(dir / "overlay/ui/screen.json")
        << R"({"screen":{"modifications":[{"array_name":"controls","operation":"insert_back","value":[{"icon":{"type":"image","texture":"textures/ui/icon","size":[8,8]}}]}]}})";
    jsonui::context ctx;
    CHECK(ctx.load_packs({dir / "overlay", dir / "base"}));
    CHECK(ctx.diagnostics().empty());
    CHECK(!ctx.changed());
    CHECK(ctx.definitions().size() == 2);
    auto screen = ctx.create<"demo.screen">();
    screen.set(player{"Steve", 20});
    auto& first = screen.layout({320, 180});
    CHECK(first.controls.size() == 4);
    CHECK(first.draws.size() == 2);
    CHECK(first.controls[1].text == "Steve" && first.controls[1].bounds.x == 3);
    CHECK(first.hit_test(5, 5) && first.hit_test(5, 5)->id == "button");
    CHECK(screen.evaluation_count() == 1 && screen.compilation_count() == 1);
    screen.set<"#name">("Steve");
    screen.layout({320, 180});
    CHECK(screen.evaluation_count() == 1);
    screen.set(jsonui::arg<"#name">("Alex"), jsonui::arg("#health", 18));
    CHECK(screen.layout({320, 180}).controls[1].text == "Alex");
    CHECK(screen.compilation_count() == 1);
    screen.layout({640, 360});
    CHECK(screen.evaluation_count() == 3);
    screen.set_variable("$gap", jsonui::value(9));
    CHECK(screen.layout({640, 360}).controls[1].bounds.x == 9);
    CHECK(screen.compilation_count() == 2);
    std::ofstream(dir / "base/extra/templates.ui", std::ios::app) << "\n";
    CHECK(ctx.changed());
    CHECK(ctx.reload());
    CHECK(!ctx.changed());
    CHECK(screen.layout({320, 180}).controls[1].text == "Alex");
    jsonui::value val;
    std::string error;
    CHECK(jsonui::value::Parse("\xef\xbb\xbf{\"z\":1, /* comment */ \"a\":\"\\u2764\",}", val, error));
    CHECK(val.object[0].first == "z" && val.object[1].first == "a");
    CHECK(!jsonui::value::Parse("{\"a\":1} garbage", val, error));
    std::cout << "pack manifest, merge, template API, binding cache, hit-test, reload, JSONC checks passed\n";
}
