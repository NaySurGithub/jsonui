#include "jsonui/detail/InputNavigation.hpp"
#include "jsonui/detail/Slider.hpp"
#include <jsonui/jsonui.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace jsonui {
namespace {

const control* lookup(const frame& scene, std::string_view path) {
    const auto index = detail::find_path(scene, path);
    if (!detail::within(scene, index, detail::modal_boundary(scene)))
        return nullptr;
    const auto& node = scene.controls[index];
    return node.enabled && node.bounds.width > 0 && node.bounds.height > 0 ? &node : nullptr;
}

std::string property(const control& node, const char* name) {
    if (const auto* entry = node.properties.Find(name))
        return entry->StringOr("");
    return {};
}

input_event event(const control& c, input_phase phase, int pointer = 0, float x = 0, float y = 0) {
    input_event result{phase, c.path, property(c, "button_id"), c.collection, c.index, pointer, x, y};
    if (const auto* mappings = c.properties.Find("button_mappings"); mappings && mappings->IsArray()) {
        for (const auto& mapping : mappings->ArrayOrEmpty()) {
            const auto* from = mapping.Find("from_button_id");
            const auto* to = mapping.Find("to_button_id");
            const auto* type = mapping.Find("mapping_type");
            const auto* ignored = mapping.Find("ignored");
            if (ignored && ignored->IsBool() && ignored->BoolOr())
                continue;
            if (!from || !to || !from->IsString() || !to->IsString())
                continue;
            const auto kind = type ? type->StringOr("pressed") : "pressed";
            if (from->StringOrEmpty() != "button.menu_select" && from->StringOrEmpty() != "button.menu_ok")
                continue;
            if ((phase == input_phase::press && kind == "pressed") ||
                (phase == input_phase::activate && (kind == "pressed" || kind == "released"))) {
                result.action = to->StringOrEmpty();
                break;
            }
        }
    }
    return result;
}

input_event change(const control& c, std::string_view key, value data, int pointer = 0, float x = 0,
                   float y = 0) {
    auto result = event(c, input_phase::change, pointer, x, y);
    result.property = key;
    result.data = std::move(data);
    return result;
}

const control* owner(const frame& scene, const control* node, std::string_view type) {
    if (!node)
        return nullptr;
    for (auto index = detail::find_path(scene, node->path); index != no_control;
         index = detail::parent_of(scene, index)) {
        if (scene.controls[index].type == type)
            return &scene.controls[index];
    }
    return nullptr;
}

const control* target(const frame& scene, float x, float y) {
    const auto* hit = scene.hit_test(x, y);

    if (const auto* slider = owner(scene, hit, "slider");
        slider && (hit == slider || hit->type == "slider_box" || slider->slider_thumb.contains(x, y)))
        return slider;

    if (hit && hit->type == "scroll_view") {
        const auto scrollIndex = detail::find_path(scene, hit->path);
        for (std::size_t i = 0; i < scene.controls.size(); ++i) {
            const auto& node = scene.controls[i];
            if (!node.enabled || node.scroll_track.height <= 0 || !node.clip.contains(x, y) ||
                !node.scroll_track.contains(x, y) || !detail::within(scene, i, scrollIndex))
                continue;
            if (owner(scene, &node, "scroll_view") == hit)
                return &node;
        }
    }
    return hit;
}

void append(std::vector<input_event>& to, std::vector<input_event> from) {
    to.insert(to.end(), std::make_move_iterator(from.begin()), std::make_move_iterator(from.end()));
}

}

std::vector<input_event> input_router::focus(const frame& scene, const control* target) {
    std::vector<input_event> events;
    const std::string next = target ? target->path : std::string{};
    if (next == focus_)
        return events;
    if (!focus_.empty())
        events.push_back({input_phase::blur, focus_});
    focus_ = next;
    if (target) {
        for (auto i = detail::parent_of(scene, detail::find_path(scene, next)); i != no_control;
             i = detail::parent_of(scene, i)) {
            if (remembered_.size() < 16384 || remembered_.contains(scene.controls[i].path))
                remembered_[scene.controls[i].path] = next;
        }
        events.push_back(event(*target, input_phase::focus));
    }
    return events;
}

std::vector<input_event> input_router::drag(const frame& scene, capture& held, float x, float y) {
    const auto* c = lookup(scene, held.event.path);
    if (!c || !std::isfinite(x) || !std::isfinite(y))
        return {};
    if (held.kind == capture_kind::slider && c->type == "slider") {
        const auto steps = detail::slider_steps(c->properties, c->property_bag);
        const bool vertical = c->slider_vertical;
        const auto length = c->slider_end - c->slider_start;
        if (length <= 0)
            return {};
        const auto position = (vertical ? y : x) - held.offset;
        const auto number = detail::slider_from_fraction((position - c->slider_start) / length, steps);
        if (std::abs(number - held.last_value) <= 1.e-7)
            return {};
        held.last_value = number;
        auto e = change(*c, "#slider_value", value(number), held.event.pointer, x, y);
        e.action = property(*c, "slider_track_button");
        return {std::move(e)};
    }
    if (held.kind == capture_kind::scrollbar && c->scroll_track.height > 0) {
        const auto* scroll = owner(scene, c, "scroll_view");
        const float travel = c->scroll_track.height - c->bounds.height;
        if (!scroll || travel <= 0 || c->scroll_max <= 0)
            return {};
        const float offset =
            std::clamp((y - held.offset - c->scroll_track.y) / travel, 0.f, 1.f) * c->scroll_max;
        if (std::abs(offset - held.last_value) <= 1.e-5)
            return {};
        held.last_value = offset;
        return {change(*scroll, "#scroll_offset", value(double(offset)), held.event.pointer, x, y)};
    }
    return {};
}

std::vector<input_event> input_router::press(const frame& scene, int pointer, float x, float y) {
    auto events = cancel(pointer);
    if (const auto* c = target(scene, x, y)) {
        if (detail::focusable(*c))
            append(events, focus(scene, c));
        capture held;
        held.event = event(*c, input_phase::press, pointer, x, y);
        held.kind = c->type == "slider"          ? capture_kind::slider
                    : c->scroll_track.height > 0 ? capture_kind::scrollbar
                                                 : capture_kind::button;
        if (held.kind == capture_kind::slider) {
            held.last_value = detail::slider_value(c->property_bag);
            if (c->slider_thumb.contains(x, y)) {
                const auto& thumb = c->slider_thumb;
                held.offset = c->slider_vertical ? y - (thumb.y + thumb.height * .5f)
                                                 : x - (thumb.x + thumb.width * .5f);
            }
        } else if (held.kind == capture_kind::scrollbar) {
            held.offset = c->bounds.contains(x, y) ? y - c->bounds.y : c->bounds.height * .5f;
            if (const auto* scroll = owner(scene, c, "scroll_view"))
                held.last_value = scroll->scroll_offset;
        }
        events.push_back(held.event);
        auto& stored = captures_.insert_or_assign(pointer, std::move(held)).first->second;
        append(events, drag(scene, stored, x, y));
    }
    return events;
}

std::vector<input_event> input_router::move(const frame& scene, int pointer, float x, float y) {
    std::vector<input_event> events;
    const auto* hovered = target(scene, x, y);
    const auto next = hovered ? hovered->path : std::string{};
    if (hover_ != next) {
        append(events, leave());
        hover_ = next;
        if (hovered) {
            events.push_back(event(*hovered, input_phase::hover_enter, pointer, x, y));
            const auto* select = hovered->properties.Find("slider_select_on_hover");
            if (hovered->type == "slider" && select && select->IsBool() && select->BoolOr())
                append(events, focus(scene, hovered));
        }
    }
    if (auto it = captures_.find(pointer); it != captures_.end())
        append(events, drag(scene, it->second, x, y));
    return events;
}

std::vector<input_event> input_router::leave() {
    if (hover_.empty())
        return {};
    auto previous = std::exchange(hover_, {});
    return {{input_phase::hover_leave, std::move(previous)}};
}

std::vector<input_event> input_router::release(const frame& scene, int pointer, float x, float y) {
    auto it = captures_.find(pointer);
    if (it == captures_.end())
        return {};
    auto held = std::move(it->second);
    captures_.erase(it);
    const auto* c = lookup(scene, held.event.path);
    if (!c) {
        held.event.phase = input_phase::cancel;
        return {std::move(held.event)};
    }
    auto result = drag(scene, held, x, y);
    result.push_back(event(*c, input_phase::release, pointer, x, y));
    if (held.kind == capture_kind::button) {
        if (const auto* under = target(scene, x, y); under && under->path == c->path)
            result.push_back(event(*c, input_phase::activate, pointer, x, y));
    }
    return result;
}

std::vector<input_event> input_router::cancel(int pointer) {
    auto it = captures_.find(pointer);
    if (it == captures_.end())
        return {};
    auto result = std::move(it->second.event);
    captures_.erase(it);
    result.phase = input_phase::cancel;
    return {std::move(result)};
}

std::vector<input_event> input_router::navigate(const frame& scene, focus_direction direction) {
    const auto current = detail::find_path(scene, focus_);
    if (detail::focusable(scene, current, detail::modal_boundary(scene))) {
        const auto& c = scene.controls[current];
        if (c.type == "slider") {
            const bool increase =
                c.slider_vertical ? direction == focus_direction::down : direction == focus_direction::right;
            const bool decrease =
                c.slider_vertical ? direction == focus_direction::up : direction == focus_direction::left;
            if (increase || decrease) {
                const auto steps = detail::slider_steps(c.properties, c.property_bag);
                const auto old = detail::slider_value(c.property_bag);
                const auto next = std::clamp(old + (increase ? 1. : -1.) * (steps > 1 ? 1. : .01), 0.,
                                             steps > 1 ? steps - 1 : 1.);
                if (next == old)
                    return {};
                auto e = change(c, "#slider_value", value(next));
                e.action =
                    property(c, increase ? "slider_small_increase_button" : "slider_small_decrease_button");
                return {std::move(e)};
            }
        }
    }
    const auto next = detail::next_focus(scene, current, direction, remembered_);
    if (next == no_control)
        return focus(scene, nullptr);
    return focus(scene, &scene.controls[next]);
}

std::vector<input_event> input_router::activate(const frame& scene) {
    const auto* c = lookup(scene, focus_);
    return c && detail::focusable(*c) ? std::vector<input_event>{event(*c, input_phase::activate)}
                                      : std::vector<input_event>{};
}

std::vector<input_event> input_router::text(const frame& scene, std::string_view text) {
    const auto* c = lookup(scene, focus_);
    if (!c || c->type != "edit_box" || text.empty())
        return {};
    auto result = event(*c, input_phase::text);
    result.text = text;
    return {std::move(result)};
}

std::vector<input_event> input_router::backspace(const frame& scene) {
    const auto* c = lookup(scene, focus_);
    if (!c || c->type != "edit_box")
        return {};
    auto result = event(*c, input_phase::text);
    result.erase = true;
    return {std::move(result)};
}

std::vector<input_event> input_router::scroll(const frame& scene, float x, float y, float amount) {
    const auto modal = detail::modal_boundary(scene);
    const control* best = nullptr;
    for (std::size_t i = 0; i < scene.controls.size(); ++i) {
        const auto& c = scene.controls[i];
        if (detail::within(scene, i, modal) && c.enabled && c.type == "scroll_view" &&
            c.bounds.contains(x, y) && c.clip.contains(x, y) && (!best || c.layer >= best->layer))
            best = &c;
    }
    if (!best || !std::isfinite(amount))
        return {};
    auto result = event(*best, input_phase::scroll, 0, x, y);
    result.wheel = amount;
    return {std::move(result)};
}

std::vector<input_event> input_router::reconcile(const frame& scene) {
    std::vector<input_event> result;
    const auto modal = detail::modal_boundary(scene);
    if (!focus_.empty() && !detail::focusable(scene, detail::find_path(scene, focus_), modal))
        result = focus(scene, nullptr);
    if (!hover_.empty() && !lookup(scene, hover_))
        append(result, leave());
    for (auto it = captures_.begin(); it != captures_.end();) {
        if (lookup(scene, it->second.event.path)) {
            ++it;
            continue;
        }
        auto cancelled = std::move(it->second.event);
        cancelled.phase = input_phase::cancel;
        result.push_back(std::move(cancelled));
        it = captures_.erase(it);
    }
    return result;
}

}
