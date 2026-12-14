#include "jsonui/detail/WidgetState.hpp"
#include "jsonui/detail/InputNavigation.hpp"

#include <algorithm>
#include <cmath>

namespace jsonui::detail {
namespace {

std::string string_property(const value& props, std::string_view name) {
    if (const auto* entry = props.Find(name))
        return entry->StringOr("");
    return {};
}

bool flag(const value& props, std::string_view name) {
    const auto* entry = props.Find(name);
    return entry && ((entry->IsBool() && entry->BoolOr()) || (entry->IsNumber() && entry->NumberOr() != 0));
}

bool continuation(unsigned char byte) {
    return (byte & 0xc0) == 0x80;
}

void pop_codepoint(std::string& text) {
    if (text.empty())
        return;
    auto at = text.size() - 1;
    while (at > 0 && continuation(static_cast<unsigned char>(text[at])))
        --at;
    text.resize(at);
}

void limit_codepoints(std::string& text, std::size_t maximum) {
    std::size_t count = 0;
    for (std::size_t at = 0; at < text.size(); ++at) {
        if (!continuation(static_cast<unsigned char>(text[at])) && count++ == maximum) {
            text.resize(at);
            break;
        }
    }
}

}

const value* widget_state::get(const control& node, std::string_view key) const {
    if (const auto instance = overrides.find(node.path); instance != overrides.end()) {
        if (const auto it = instance->second.find(std::string(key)); it != instance->second.end())
            return &it->second;
    }
    return node.property_bag.Find(key);
}

void widget_state::prune(const std::unordered_set<std::string>& previous,
                         const std::unordered_set<std::string>& live) {
    const auto removed = [&](const std::string& path) {
        return previous.contains(path) && !live.contains(path);
    };
    std::erase_if(properties, [&](const auto& entry) {
        return removed(entry.first);
    });
    std::erase_if(overrides, [&](const auto& entry) {
        return removed(entry.first);
    });
    std::erase_if(scroll_offsets, [&](const auto& entry) {
        return removed(entry.first);
    });
    std::erase_if(pressed, [&](const auto& entry) {
        return removed(entry.second);
    });
    std::erase_if(local_writes, [&](const auto& entry) {
        return removed(entry.second.path);
    });
}

void widget_state::set(std::string_view path, std::string_view key, value data) {
    if (path.empty() || !key.starts_with('#'))
        return;
    if (overrides.size() < 100000 || overrides.contains(std::string(path)))
        overrides[std::string(path)].insert_or_assign(std::string(key), std::move(data));
}

std::optional<binding_write> widget_state::write(const control& node, std::string_view key, value data) {
    set(node.path, key, data);

    for (const auto& spec : node.binding_specs) {
        const auto name = string_property(spec, "binding_name");
        auto target = string_property(spec, "binding_name_override");
        if (target.empty())
            target = name;
        if (target != key || !name.starts_with('#') || name.find_first_of(" ()\t") != std::string::npos)
            continue;
        const auto kind = string_property(spec, "binding_type");
        if (kind != "" && kind != "global" && kind != "collection")
            continue;
        auto collection = kind == "collection" ? string_property(spec, "binding_collection_name") : "";
        if (kind == "collection" && (collection.empty() || collection != node.collection || node.index < 0))
            continue;
        binding_write result{name, collection, node.path, node.index, std::move(data)};

        local_writes.insert_or_assign(node.path + "\n" + std::string(key), result);
        return result;
    }
    return std::nullopt;
}

std::vector<std::string> widget_state::external_write(std::string_view name, std::string_view collection) {
    std::vector<std::string> changed;
    for (auto it = local_writes.begin(); it != local_writes.end();) {
        const auto& binding = it->second;
        if (binding.collection != collection || (!name.empty() && binding.name != name)) {
            ++it;
            continue;
        }
        const auto key = it->first.substr(binding.path.size() + 1);
        if (auto values = overrides.find(binding.path); values != overrides.end()) {
            values->second.erase(key);
            if (values->second.empty())
                overrides.erase(values);
        }
        changed.push_back(binding.path);
        it = local_writes.erase(it);
    }
    return changed;
}

std::vector<binding_write> widget_state::apply(const frame& scene, const input_event& event) {
    std::vector<binding_write> writes;
    const auto index = find_path(scene, event.path);
    const auto* node = index == no_control ? nullptr : &scene.controls[index];
    const auto mark = [&](std::string_view key, bool enabled) {
        if (event.path.empty())
            return;
        if (enabled) {
            if (properties.size() < 100000 || properties.contains(event.path))
                properties[event.path].insert_or_assign(std::string(key), value(true));
        } else if (auto it = properties.find(event.path); it != properties.end()) {
            it->second.erase(std::string(key));
            if (it->second.empty())
                properties.erase(it);
        }
    };
    const auto publish = [&](std::string_view key, value data) {
        if (node) {
            if (auto binding = write(*node, key, std::move(data)))
                writes.push_back(std::move(*binding));
        }
    };
    switch (event.phase) {
    case input_phase::focus:
        mark("#focused", true);
        break;
    case input_phase::blur:
        mark("#focused", false);
        break;
    case input_phase::hover_enter:
        mark("#hovered", true);
        break;
    case input_phase::hover_leave:
        mark("#hovered", false);
        break;
    case input_phase::press:
        if (node && node->enabled) {
            pressed[event.pointer] = event.path;
            mark("#pressed", true);
        }
        break;
    case input_phase::release:
    case input_phase::cancel:
        pressed.erase(event.pointer);
        if (std::ranges::none_of(pressed, [&](const auto& p) {
                return p.second == event.path;
            }))
            mark("#pressed", false);
        break;
    case input_phase::activate:
        if (node && node->enabled && (node->type == "toggle" || node->type == "dropdown")) {
            const auto* old = get(*node, "#toggle_state");
            const bool checked = old ? old->BoolOr(false) : flag(node->properties, "toggle_default_state");
            const auto group = string_property(node->properties, "toggle_name");
            if (!group.empty() && flag(node->properties, "radio_toggle_group")) {
                const auto* selected = node->property_bag.Find("#toggle_index");
                if (selected && selected->IsNumber() && std::isfinite(selected->NumberOr()) &&
                    selected->NumberOr() >= 0 && selected->NumberOr() < 1000000)
                    radio_selection[group] = static_cast<int>(selected->NumberOr());
                publish("#toggle_state", value(true));
            } else {
                publish("#toggle_state", value(!checked));
            }
        }
        break;
    case input_phase::change:
        if (!node || !node->enabled)
            break;
        if (event.property == "#scroll_offset" && node->type == "scroll_view" && event.data.IsNumber() &&
            std::isfinite(event.data.NumberOr())) {
            scroll_offsets[node->path] =
                static_cast<float>(std::clamp(event.data.NumberOr(), 0., double(node->scroll_range)));
        } else if (event.property == "#slider_value" && node->type == "slider" && event.data.IsNumber() &&
                   std::isfinite(event.data.NumberOr())) {
            publish(event.property, event.data);
        }
        break;
    case input_phase::scroll:
        if (node && node->enabled && node->type == "scroll_view" && std::isfinite(event.wheel)) {
            const float old =
                scroll_offsets.contains(node->path) ? scroll_offsets[node->path] : node->scroll_offset;
            scroll_offsets[node->path] = std::clamp(old + event.wheel, 0.f, node->scroll_range);
        }
        break;
    case input_phase::text:
        if (node && node->enabled && node->type == "edit_box") {
            const auto* current = get(*node, "#property_field");
            auto text = current ? current->StringOr("") : node->text;
            if (event.erase) {
                pop_codepoint(text);
            } else {
                auto addition = event.text;
                if (!flag(node->properties, "multiline")) {
                    std::erase(addition, '\r');
                    std::erase(addition, '\n');
                }
                text += addition;
            }
            const auto* limit = node->properties.Find("max_length");
            const auto max = limit && limit->IsNumber() && std::isfinite(limit->NumberOr())
                                 ? std::clamp(limit->NumberOr(), 0., 65536.)
                                 : 65536.;
            limit_codepoints(text, static_cast<std::size_t>(max));
            publish("#property_field", value(std::move(text)));
        }
        break;
    }
    return writes;
}

}
