#include "jsonui/detail/layout/WidgetVisuals.hpp"
#include "jsonui/detail/UiExpr.hpp"
#include "jsonui/detail/UiLayout.hpp"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <span>
#include <string_view>

namespace jsonui::engine::layout {
namespace {

bool state(const LNode& node, const char* key, bool fallback = false) {
    if (const auto* value = node.bag.Find(key))
        return Truthy(*value);
    return fallback;
}

std::string_view name_of(const LNode& node, const char* role) {
    const auto* value = node.Get(role);
    return value && value->IsString() ? std::string_view(value->StringOrEmpty()) : std::string_view{};
}

// Shows the first visible child named by `preference` and hides the other children named by `roles`.
// Runs for every widget on every layout, so it works on views of the property strings.
void select_artwork(LNode& node, std::initializer_list<const char*> roles,
                    std::initializer_list<const char*> preference) {
    std::array<std::string_view, 8> variants{};
    std::size_t count = 0;
    for (const char* role : roles)
        if (const auto name = name_of(node, role); !name.empty() && count < variants.size())
            variants[count++] = name;
    if (!count)
        return;

    std::string_view chosen;
    for (const char* role : preference) {
        const auto name = name_of(node, role);
        if (name.empty())
            continue;
        if (std::ranges::any_of(node.kids, [&](const auto& child) {
                return child->id == name && child->visible;
            })) {
            chosen = name;
            break;
        }
    }

    if (chosen.empty())
        return;
    const auto named = std::span(variants).first(count);
    for (auto& child : node.kids)
        if (std::ranges::find(named, std::string_view(child->id)) != named.end())
            child->paint = child->id == chosen;
}

void button_artwork(LNode& node, bool hover, bool pressed) {
    const auto roles = {"default_control", "hover_control", "pressed_control", "locked_control",
                        "locked_hover_control"};
    if (!node.enabled) {
        if (hover)
            select_artwork(node, roles, {"locked_hover_control", "locked_control", "default_control"});
        else
            select_artwork(node, roles, {"locked_control", "default_control"});
    } else if (pressed) {
        select_artwork(node, roles, {"pressed_control", "hover_control", "default_control"});
    } else if (hover) {
        select_artwork(node, roles, {"hover_control", "default_control"});
    } else {
        select_artwork(node, roles, {"default_control"});
    }
}

void toggle_artwork(LNode& node, bool hover) {
    const bool checked = state(node, "#toggle_state", node.Bool("toggle_default_state", false));
    const auto roles = {"checked_control",
                        "unchecked_control",
                        "checked_hover_control",
                        "unchecked_hover_control",
                        "checked_locked_control",
                        "unchecked_locked_control",
                        "checked_locked_hover_control",
                        "unchecked_locked_hover_control"};
    if (checked) {
        if (!node.enabled && hover)
            select_artwork(node, roles,
                           {"checked_locked_hover_control", "checked_locked_control", "checked_control"});
        else if (!node.enabled)
            select_artwork(node, roles, {"checked_locked_control", "checked_control"});
        else if (hover)
            select_artwork(node, roles, {"checked_hover_control", "checked_control"});
        else
            select_artwork(node, roles, {"checked_control"});
    } else {
        if (!node.enabled && hover)
            select_artwork(
                node, roles,
                {"unchecked_locked_hover_control", "unchecked_locked_control", "unchecked_control"});
        else if (!node.enabled)
            select_artwork(node, roles, {"unchecked_locked_control", "unchecked_control"});
        else if (hover)
            select_artwork(node, roles, {"unchecked_hover_control", "unchecked_control"});
        else
            select_artwork(node, roles, {"unchecked_control"});
    }
}

}

bool IsWidgetArtwork(const LNode& parent, std::string_view child) {
    if (parent.type != "button" && parent.type != "edit_box" && parent.type != "toggle" &&
        parent.type != "dropdown" && parent.type != "slider" && parent.type != "slider_box")
        return false;
    for (const auto* key :
         {"default_control", "hover_control", "pressed_control", "locked_control", "locked_hover_control",
          "checked_control", "unchecked_control", "checked_hover_control", "unchecked_hover_control",
          "checked_locked_control", "unchecked_locked_control", "checked_locked_hover_control",
          "unchecked_locked_hover_control", "background_control", "background_hover_control",
          "progress_control", "progress_hover_control"}) {
        if (const auto name = name_of(parent, key); !name.empty() && name == child)
            return true;
    }
    return false;
}

void ApplyWidgetVisuals(LNode& node) {
    const bool hover = state(node, "#hovered") || state(node, "#focused");
    const bool pressed = state(node, "#pressed");
    if (node.type == "button" || node.type == "edit_box")
        button_artwork(node, hover, pressed);
    else if (node.type == "toggle" || node.type == "dropdown")
        toggle_artwork(node, hover);

    else if (node.type == "slider") {
        const auto background = {"background_control", "background_hover_control"};
        const auto progress = {"progress_control", "progress_hover_control"};
        const auto bar = {"default_control", "hover_control"};
        if (hover && node.enabled) {
            select_artwork(node, background, {"background_hover_control", "background_control"});
            select_artwork(node, progress, {"progress_hover_control", "progress_control"});
            select_artwork(node, bar, {"hover_control", "default_control"});
        } else {
            select_artwork(node, background, {"background_control"});
            select_artwork(node, progress, {"progress_control"});
            select_artwork(node, bar, {"default_control"});
        }
        const auto thumb = node.Str("slider_box_control", "slider_box");
        for (auto& child : node.kids) {
            if (child->id == thumb || child->type == "slider_box") {
                child->bag.Set("#hovered", json::Value(hover));
                child->bag.Set("#pressed", json::Value(pressed));
            }
        }
    } else if (node.type == "slider_box") {
        button_artwork(node, hover, pressed);
    }

    if (node.type == "edit_box") {
        const auto target = node.Str("text_control", "display_text");
        const auto placeholder = node.Str("place_holder_control", "place_holder_control");
        const auto* field = node.bag.Find("#property_field");
        const std::string text = field && field->IsString() ? field->StringOrEmpty() : std::string();
        const bool selected = state(node, "#edit_selected");
        const auto copy = [&](LNode& label, const char* key) {
            if (const auto* v = node.bag.Find(key))
                label.bag.Set(key, *v);
        };
        const auto visit = [&](const auto& self, LNode& parent) -> void {
            for (auto& child : parent.kids) {
                if (child->id == target && child->type == "label") {
                    if (field && field->IsString()) {
                        child->text = text;
                        child->bag.Set("#text", *field);
                    }
                    // Edit projection: literal text (no localization or formatting), caret and selection.
                    child->bag.Set("#edit_display_text", json::Value(child->text));
                    copy(*child, "#edit_caret");
                    copy(*child, "#edit_anchor");
                    child->bag.Set("#edit_selected", json::Value(selected));
                } else if (child->id == placeholder) {
                    child->paint = text.empty() && !selected;
                    if (child->paint && child->type == "label" && selected)
                        child->paint = false;
                } else {
                    self(self, *child);
                }
            }
        };
        visit(visit, node);
    }
    if (node.type == "dropdown") {
        const auto content = node.Str("dropdown_content_control", node.Str("dropdown_content"));
        const bool expanded = state(node, "#toggle_state", node.Bool("toggle_default_state", false));
        if (!content.empty()) {
            for (auto& child : node.kids) {
                if (child->id == content)
                    child->paint = expanded;
            }
        }
    }
    for (auto& child : node.kids)
        ApplyWidgetVisuals(*child);
}

}
