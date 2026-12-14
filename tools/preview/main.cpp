#include "Presenter.hpp"
#include <jsonui/jsonui.hpp>
#include <jsonui/sprite.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#define EXPORT EMSCRIPTEN_KEEPALIVE

EM_JS(float, measure_text, (const char* text, float scale, int font), {
    return Module.measureUiText ? Module.measureUiText(UTF8ToString(text), scale, font)
                                : UTF8ToString(text).length * 6 * scale;
});
#else
#define EXPORT

float measure_text(const char* text, float scale, int) {
    return std::char_traits<char>::length(text) * 6 * scale;
}
#endif

namespace {
using namespace jsonui;
context ui;
std::optional<screen> active;
std::unique_ptr<assets> resources;
std::unique_ptr<preview::Presenter> presenter;
input_router input;
std::string response;
std::string error;
std::vector<std::filesystem::path> roots;
extent viewport{320, 180};

value array(rect r) {
    auto v = value::MakeArray();
    for (const float x : {r.x, r.y, r.width, r.height})
        v.Push(value(static_cast<double>(x)));
    return v;
}

const char* answer(value result) {
    response = result.Dump();
    return response.c_str();
}

void install_services() {
    services svc;
    svc.textWidth = [](const std::string& text, float scale, font_kind font) {
        return measure_text(text.c_str(), scale, int(font));
    };
    svc.lineHeight = [](float scale, font_kind font) {
        return (font == font_kind::Ten ? 11.f : 9.f) * scale;
    };
    active->set_services(std::move(svc));
}

const char* events(const std::vector<input_event>& list) {
    active->apply_input(list);
    auto result = value::MakeArray();
    for (const auto& event : list) {
        auto v = value::MakeObject();
        v.Set("phase", value(int(event.phase)));
        v.Set("path", value(event.path));
        v.Set("action", value(event.action));
        v.Set("index", value(event.index));
        v.Set("collection", value(event.collection));
        if (!event.property.empty()) {
            v.Set("property", value(event.property));
            v.Set("value", event.data);
        }
        result.Push(std::move(v));
    }
    return answer(std::move(result));
}
}

extern "C" {
EXPORT const char* jsonui_preview_error() {
    return error.c_str();
}

EXPORT const char* jsonui_preview_load(const char* paths) {
    try {
        jsonui::value input;
        if (!jsonui::value::Parse(paths, input, error) || !input.IsArray())
            return nullptr;
        std::vector<std::filesystem::path> candidate;
        for (const auto& v : input.array)
            if (v.IsString())
                candidate.emplace_back(v.string);
        if (!ui.load_packs(candidate)) {
            error = "No UI definitions found";
            return nullptr;
        }
        roots = std::move(candidate);
        resources = std::make_unique<jsonui::assets>(roots);
        active.reset();
        ::input = {};
        auto result = jsonui::value::MakeObject();
        auto definitions = jsonui::value::MakeArray();
        for (const auto& def : ui.definitions())
            definitions.Push(jsonui::value(def));
        auto diagnostics = jsonui::value::MakeArray();
        for (const auto& message : ui.diagnostics())
            diagnostics.Push(jsonui::value(message));
        result.Set("definitions", std::move(definitions));
        result.Set("diagnostics", std::move(diagnostics));
        return answer(std::move(result));
    } catch (const std::exception& e) {
        error = e.what();
        return nullptr;
    }
}

EXPORT int jsonui_preview_create(const char* name) {
    try {
        auto next = ui.create(name);
        active.emplace(std::move(next));
        ::input = {};
        install_services();
        active->fire("screen.entrance");
        return 1;
    } catch (const std::exception& e) {
        error = e.what();
        return 0;
    }
}

EXPORT int jsonui_preview_bindings(const char* json) {
    if (!active)
        return 0;
    try {
        jsonui::value bag;
        if (!jsonui::value::Parse(json, bag, error) || !bag.IsObject())
            return 0;
        for (const auto& [name, v] : bag.object) {
            if (name.starts_with('#'))
                active->set(name, v);
            else if (name.starts_with('$'))
                active->set_variable(name, v);
            else if (v.IsArray()) {
                std::vector<bindings> rows;
                for (const auto& row : v.array)
                    if (row.IsObject()) {
                        bindings b;
                        for (const auto& [k, x] : row.object)
                            b.emplace(k, x);
                        rows.push_back(std::move(b));
                    }
                active->set_collection(name, std::move(rows));
            }
        }
        return 1;
    } catch (const std::exception& e) {
        error = e.what();
        return 0;
    }
}

EXPORT void jsonui_preview_invalidate() {
    if (resources)
        resources->invalidate();
    if (active)
        active->invalidate();
}

EXPORT const char* jsonui_preview_frame(float width, float height, double dt) {
    try {
        if (!active)
            return nullptr;
        viewport = {width, height};
        active->update(dt);
        const auto& frame = active->layout(viewport);
        auto reconciled = ::input.reconcile(frame);
        if (!reconciled.empty()) {
            active->apply_input(reconciled);
            active->layout(viewport);
        }
        auto result = value::MakeObject();
        auto commands = value::MakeArray();
        for (const auto& draw : frame.draws) {
            const auto& c = frame.controls[draw.control_index];
            auto node = value::MakeObject();
            node.Set("kind", value(c.type));
            node.Set("path", value(c.path));
            node.Set("bounds", array(c.bounds));
            node.Set("clip", array(c.clip));
            node.Set("alpha", value(double(c.alpha)));
            node.Set("text", value(c.text));
            node.Set("properties", c.properties);
            node.Set("enabled", value(c.enabled));
            auto lines = value::MakeArray();
            for (const auto& line : c.lines)
                lines.Push(value(line));
            node.Set("lines", std::move(lines));
            if (draw.kind == command_kind::image) {
                if (const auto* ref = c.properties.Find("texture"); ref && ref->IsString()) {
                    node.Set("texture", *ref);
                    if (auto tex = resources->texture(ref->string)) {
                        node.Set("file", value(tex->path.generic_string()));
                        auto quads = value::MakeArray();
                        for (const auto& quad : sprite_geometry(c, *tex)) {
                            auto q = value::MakeObject();
                            q.Set("dst", array(quad.destination));
                            q.Set("src", array(quad.source));
                            quads.Push(std::move(q));
                        }
                        node.Set("quads", std::move(quads));
                    }
                }
            }
            commands.Push(std::move(node));
        }
        auto missing = value::MakeArray();
        for (const auto& name : active->report().missingControls)
            missing.Push(value(name));
        result.Set("draws", std::move(commands));
        result.Set("missing", std::move(missing));
        result.Set("animating", value(active->animating()));
        return answer(std::move(result));
    } catch (const std::exception& e) {
        error = e.what();
        return nullptr;
    }
}

EXPORT const char* jsonui_preview_pointer(int phase, int pointer, float x, float y) {
    if (!active)
        return nullptr;
    const auto& scene = active->layout(viewport);
    if (phase == 0)
        return events(::input.press(scene, pointer, x, y));
    if (phase == 1)
        return events(::input.release(scene, pointer, x, y));
    if (phase == 2)
        return events(::input.cancel(pointer));
    if (phase == 3)
        return events(::input.move(scene, pointer, x, y));
    if (phase == 4)
        return events(::input.leave());
    return "[]";
}

EXPORT const char* jsonui_preview_key(int key) {
    if (!active)
        return nullptr;
    const auto& scene = active->layout(viewport);
    if (key == 6)
        return events(::input.activate(scene));
    if (key == 7)
        return events(::input.backspace(scene));
    if (key >= 0 && key <= 5)
        return events(::input.navigate(scene, static_cast<focus_direction>(key)));
    return "[]";
}

EXPORT const char* jsonui_preview_text(const char* text) {
    if (!active || !text)
        return "[]";
    return events(::input.text(active->layout(viewport), text));
}

EXPORT int jsonui_preview_text_focus() {
    if (!active)
        return 0;
    for (const auto& control : active->layout(viewport).controls) {
        if (control.path == ::input.focused())
            return control.type == "edit_box";
    }
    return 0;
}

EXPORT const char* jsonui_preview_scroll(float x, float y, float amount) {
    if (!active)
        return nullptr;
    return events(::input.scroll(active->layout(viewport), x, y, amount));
}

EXPORT int jsonui_preview_present(unsigned w, unsigned h, const uint8_t* bytes, size_t size) {
    try {
        if (!presenter)
            presenter = std::make_unique<preview::Presenter>();
        return presenter->present(w, h, std::span(bytes, size));
    } catch (const std::exception& e) {
        error = e.what();
        return 0;
    }
}
}

int main() {
    return 0;
}
