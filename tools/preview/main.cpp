#include "Presenter.hpp"
#include <jsonui/detail/UiReference.hpp>
#include <jsonui/jsonui.hpp>
#include <jsonui/sprite.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#define EXPORT EMSCRIPTEN_KEEPALIVE

EM_JS(float, measure_text, (const char* text, float scale, int font), {
    return Module.measureUiText ? Module.measureUiText(UTF8ToString(text), scale, font)
                                : UTF8ToString(text).length * 6 * scale;
});

EM_JS(int, copy_pixels, (uint8_t* destination, size_t size), {
    if (!Module.copyUiPixels)
        return 0;
    return Module.copyUiPixels(HEAPU8.subarray(destination, destination + size)) ? 1 : 0;
});
#else
#define EXPORT

float measure_text(const char* text, float scale, int) {
    return std::char_traits<char>::length(text) * 6 * scale;
}

int copy_pixels(uint8_t*, size_t) {
    return 0;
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
std::vector<uint8_t> framebuffer;
value host_data = value::MakeObject();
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

void install_services(screen& target) {
    services svc;
    svc.textWidth = [](const std::string& text, float scale, font_kind font) {
        return measure_text(text.c_str(), scale, int(font));
    };
    svc.lineHeight = [](float scale, font_kind font) {
        return (font == font_kind::Ten ? 11.f : 9.f) * scale;
    };
    svc.textureSize = [](const std::string& name, int& w, int& h) {
        auto asset = resources ? resources->texture(name) : std::nullopt;
        if (!asset || !asset->width || !asset->height)
            return false;
        w = asset->width;
        h = asset->height;
        return true;
    };
    svc.textureBaseSize = [](const std::string& name, int& w, int& h) {
        auto asset = resources ? resources->texture(name) : std::nullopt;
        if (!asset || !asset->metadata.baseW || !asset->metadata.baseH)
            return false;
        w = asset->metadata.baseW;
        h = asset->metadata.baseH;
        return true;
    };
    svc.localize = [](const std::string& key) {
        return resources ? resources->localize(key) : key;
    };
    target.set_services(std::move(svc));
}

value parse_object(const char* source) {
    if (!source || std::string_view(source).size() > 2 * 1024 * 1024)
        throw std::invalid_argument("Document is empty or exceeds 2 MiB");
    value doc;
    std::string message;
    if (!value::Parse(source, doc, message))
        throw std::invalid_argument(message);
    if (!doc.IsObject())
        throw std::invalid_argument("Expected a JSON object");
    return doc;
}

void validate_host(const value& bag) {
    for (const auto& [name, data] : bag.ObjectOrEmpty()) {
        if (name.empty())
            throw std::invalid_argument("Host data names cannot be empty");
        if (name.starts_with('#') || name.starts_with('$'))
            continue;
        if (!data.IsArray() || data.ArrayOrEmpty().size() > 16384)
            throw std::invalid_argument("Collection '" + name + "' must be an array of objects");
        for (const auto& row : data.ArrayOrEmpty())
            if (!row.IsObject())
                throw std::invalid_argument("Collection '" + name + "' contains a non-object row");
    }
}

void apply_host(screen& target, const value& next, const value& previous = value::MakeObject()) {
    validate_host(next);
    for (const auto& [name, data] : previous.ObjectOrEmpty()) {
        if (next.Has(name))
            continue;
        if (name.starts_with('#'))
            target.unset(name);
        else if (name.starts_with('$'))
            target.unset_variable(name);
        else
            target.set_collection(name, {});
    }
    for (const auto& [name, data] : next.ObjectOrEmpty()) {
        if (name.starts_with('#'))
            target.set(name, data);
        else if (name.starts_with('$'))
            target.set_variable(name, data);
        else {
            std::vector<bindings> rows;
            rows.reserve(data.ArrayOrEmpty().size());
            for (const auto& row : data.ArrayOrEmpty()) {
                bindings properties;
                for (const auto& [key, item] : row.ObjectOrEmpty())
                    properties.emplace(key, item);
                rows.push_back(std::move(properties));
            }
            target.set_collection(name, std::move(rows));
        }
    }
}

void activate(screen next, value data) {
    install_services(next);
    apply_host(next, data);
    next.fire("screen.entrance");
    next.layout(viewport);
    active.emplace(std::move(next));
    host_data = std::move(data);
    ::input = {};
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
        if (!jsonui::value::Parse(paths, input, error))
            return nullptr;
        auto read_paths = [](const value& list) {
            if (!list.IsArray())
                throw std::invalid_argument("Expected a list of resource directories");
            std::vector<std::filesystem::path> result;
            for (const auto& v : list.ArrayOrEmpty()) {
                if (!v.IsString())
                    throw std::invalid_argument("Resource directories must be strings");
                result.emplace_back(v.StringOrEmpty());
            }
            return result;
        };
        std::vector<std::filesystem::path> definition_roots, asset_roots;
        if (input.IsArray()) {
            definition_roots = read_paths(input);
            asset_roots = definition_roots;
        } else if (input.IsObject()) {
            const auto* definitions = input.Find("ui");
            const auto* assets = input.Find("assets");
            if (!definitions || !assets)
                throw std::invalid_argument("Expected ui and assets directory lists");
            definition_roots = read_paths(*definitions);
            asset_roots = read_paths(*assets);
        } else {
            throw std::invalid_argument("Expected resource directory lists");
        }
        context next;
        if (!definition_roots.empty())
            next.load_packs(std::move(definition_roots));
        auto next_resources = std::make_unique<jsonui::assets>(std::move(asset_roots));
        next_resources->load_language("en_US");
        ui = std::move(next);
        resources = std::move(next_resources);
        if (active)
            active->invalidate();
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
        activate(ui.create(name), host_data);
        return 1;
    } catch (const std::exception& e) {
        error = e.what();
        return 0;
    }
}

EXPORT const char* jsonui_preview_definition(const char* name) {
    try {
        response = ui.definition_document(name).Dump(4);
        return response.c_str();
    } catch (const std::exception& e) {
        error = e.what();
        return nullptr;
    }
}

EXPORT const char* jsonui_preview_compile(const char* source, const char* preferred, const char* bindings) {
    try {
        auto doc = parse_object(source);
        auto data = parse_object(bindings);
        validate_host(data);
        if (!doc.Has("namespace") && (doc.Has("type") || doc.Has("controls"))) {
            auto wrapped = value::MakeObject();
            wrapped.Set("namespace", value("preview"));
            wrapped.Set("main", std::move(doc));
            doc = std::move(wrapped);
        }
        const auto* space = doc.Find("namespace");
        if (!space || !space->IsString() || space->StringOrEmpty().empty() ||
            space->StringOrEmpty().contains('.'))
            throw std::invalid_argument("Add a nonempty namespace, or paste a single control object");
        auto choices = value::MakeArray();
        std::string selected, first_screen;
        for (const auto& [key, def] : doc.ObjectOrEmpty()) {
            if (key == "namespace" || !def.IsObject())
                continue;
            const auto name = engine::reference::SplitName(key);
            if (name.empty() || name.contains('/') || name.starts_with('$'))
                continue;
            const auto* type = def.Find("type");
            const auto* anim = def.Find("anim_type");
            if (anim && !type)
                continue;
            const auto full = space->StringOrEmpty() + "." + name;
            choices.Push(value(full));
            if (selected.empty())
                selected = full;
            if (type && type->StringOr("") == "screen" && first_screen.empty())
                first_screen = full;
        }
        if (selected.empty())
            throw std::invalid_argument("No controls found in the document");
        if (!first_screen.empty())
            selected = first_screen;
        for (const auto& choice : choices.ArrayOrEmpty())
            if (preferred && choice.StringOrEmpty() == preferred)
                selected = choice.StringOrEmpty();
        activate(ui.create_document(std::move(doc), selected), std::move(data));
        auto result = value::MakeObject();
        result.Set("selected", value(selected));
        result.Set("definitions", std::move(choices));
        return answer(std::move(result));
    } catch (const std::exception& e) {
        error = e.what();
        return nullptr;
    }
}

EXPORT int jsonui_preview_bindings(const char* json) {
    if (!active)
        return 0;
    try {
        auto data = parse_object(json);
        apply_host(*active, data, host_data);
        host_data = std::move(data);
        return 1;
    } catch (const std::exception& e) {
        error = e.what();
        return 0;
    }
}

EXPORT void jsonui_preview_refresh_language() {
    if (resources)
        resources->load_language("en_US");
    if (active)
        active->invalidate();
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
                    if (auto tex = resources ? resources->texture(ref->StringOrEmpty()) : std::nullopt) {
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
        auto unresolved = value::MakeArray();
        for (const auto& name : active->report().unresolvedVariables)
            unresolved.Push(value(name));
        result.Set("unresolved", std::move(unresolved));
        result.Set("control_count", value(int(frame.controls.size())));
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

EXPORT int jsonui_preview_present(unsigned w, unsigned h) {
    try {
        if (!w || !h || w > 4096 || h > 4096)
            return 0;
        framebuffer.resize(size_t(w) * h * 4);
        if (!copy_pixels(framebuffer.data(), framebuffer.size()))
            return 0;
        if (!presenter)
            presenter = std::make_unique<preview::Presenter>();
        return presenter->present(w, h, framebuffer);
    } catch (const std::exception& e) {
        error = e.what();
        return 0;
    }
}
}

int main() {
    return 0;
}
