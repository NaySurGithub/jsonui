#include "Document.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace jsonui;
namespace fs = std::filesystem;

static void check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

static std::string read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file)
        throw std::runtime_error("Could not read " + path.string());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

int main(int argc, char** argv) {
    try {
        context base;
        auto label = preview::prepare_document(base, R"({"type":"label","text":"Hello"})", "preview");
        check(label.selected == "preview.main", "bare label selection");
        check(base.create_document(label.document, label.selected).layout({320,180}).controls.front().text == "Hello", "bare label text");
        auto fragment = preview::prepare_document(base, R"("title": {"type":"label","text":"// text",}, // comment
        )", "sample");
        check(fragment.selected == "sample.title", "named pasted fragment with comments and trailing comma");
        auto array = preview::prepare_document(base, R"([{"label":{"type":"label","text":"a"}}])", "preview");
        auto screen = base.create_document(array.document, array.selected);
        check(screen.layout({320,180}).controls.size() == 2, "controls array wraps in panel");
        auto inherited = preview::prepare_document(base, R"({"namespace":"test","icon":{"type":"image"},"base":{"type":"screen"},"test_screen@base":{},"animation":{"anim_type":"wait"}})", "preview");
        check(inherited.selected == "test.test_screen", "select inherited named screen before icons");
        check(inherited.entries.size() == 3, "exclude animation from root choices");
        auto explicit_screen = preview::prepare_document(base, R"({"namespace":"test","helper":{"type":"panel"},"base":{"type":"screen"},"test_screen@base":{},"actual":{"type":"screen"}})", "preview");
        check(explicit_screen.selected == "test.actual", "prefer explicitly declared non-base screen");
        auto variable = preview::prepare_document(base, R"({"namespace":"test","root":{"type":"screen","variables":{"requires":true,"$label":"object variables"},"controls":[{"text":{"type":"label","text":"$label"}}]}})", "preview");
        auto variable_screen = base.create_document(variable.document, variable.selected);
        check(variable_screen.layout({320,180}).controls.back().text == "object variables", "object-form conditional variable");
        auto selected = preview::prepare_document(base, inherited.document.Dump(), "preview", "test.icon");
        check(selected.selected == "test.icon", "retain explicitly selected preview root");
        auto cycle = preview::prepare_document(base, R"({"a@b":{},"b@a":{},"main":{"type":"screen"}})", "preview");
        check(cycle.selected == "preview.main", "cyclic root classification is bounded");
        bool failed = false;
        try { (void)preview::prepare_document(base, "{\"foo\":", "preview"); } catch (const std::invalid_argument&) { failed = true; }
        check(failed, "reject malformed fragment");
        if (argc > 1) {
            const fs::path pack(argv[1]);
            check(base.load_packs({pack}), "load supplied corpus");
            check(base.definitions().size() > 6000, "load actual registered definitions");
            auto real = preview::prepare_document(base, read(pack / "ui/pause_screen.json"), "preview");
            check(real.selected == "pause.pause_screen", "real pause file selects its inherited screen");
            auto actual = base.create_document(real.document, real.selected);
            actual.set_variable("$desktop_screen", value(true));
            actual.set_variable("$pocket_screen", value(false));
            actual.set_variable("$ignore_edu_pause", value(true));
            actual.set_variable("$touch", value(false));
            for (auto name : {"$left_horizontal_safezone_size", "$right_horizontal_safezone_size", "$top_vertical_safezone_size", "$bottom_vertical_safezone_size"})
                actual.set_variable(name, value(0));
            const auto& layout = actual.layout({480,270});
            check(!layout.controls.empty() && layout.controls.front().type == "screen", "real pause layout has screen root");
            std::cout << base.definitions().size() << " registered definitions; " << layout.controls.size()
                      << " visible pause controls; " << layout.draws.size() << " draw commands; "
                      << actual.report().missingControls.size() << " missing controls; " << actual.report().unresolvedVariables.size() << " unresolved variables\n";
            auto copied = preview::prepare_document(base, R"("preview_screen@common.base_screen": {"$screen_content":"pause.pause_screen_content"},)", "preview");
            auto resolved = base.create_document(copied.document, copied.selected);
            const auto& frame = resolved.layout({480,270});
            check(!frame.controls.empty() && frame.controls.front().type == "screen", "cross-file inherited fragment");
            for (auto file : {"hud_screen.json", "chest_screen.json", "inventory_screen.json", "ui_common.json", "in_bed_screen.json", "settings_screen.json"}) {
                auto other = preview::prepare_document(base, read(pack / "ui" / file), "preview");
                auto ui = base.create_document(other.document, other.selected);
                ui.set_variable("$desktop_screen", value(false));
                ui.set_variable("$pocket_screen", value(true));
                ui.set_variable("$touch", value(true));
                ui.set_variable("$mouse", value(false));
                for (auto name : {"$left_horizontal_safezone_size", "$right_horizontal_safezone_size", "$top_vertical_safezone_size", "$bottom_vertical_safezone_size"}) ui.set_variable(name, value(0));
                auto& frame = ui.layout({360,640});
                if (std::string_view(file) == "hud_screen.json") check(other.selected == "hud.hud_screen", "large HUD chooses actual screen");
                if (std::string_view(file) == "in_bed_screen.json") check(other.selected == "bed.in_bed_screen", "bed chooses actual screen");
                if (std::string_view(file) == "settings_screen.json") check(other.selected == "settings.screen_controls_and_settings", "settings chooses actual settings screen");
                check(frame.controls.front().type == "screen", "real mobile screen root");
                std::cout << file << " -> " << other.selected << ": " << frame.controls.size() << " visible controls, " << frame.draws.size() << " draws\n";
                check(!frame.controls.empty(), "real file instantiated");
            }
        }
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
