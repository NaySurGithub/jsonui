#pragma once

#include <jsonui/detail/JsonUi.hpp>
#include <jsonui/frame.hpp>
#include <jsonui/input.hpp>

#include <optional>
#include <unordered_map>

namespace jsonui::detail {

struct binding_write {
    std::string name;
    std::string collection;
    std::string path;
    int row = -1;
    value data;
};

class widget_state {
  public:
    std::unordered_map<std::string, engine::Vars> properties;
    std::unordered_map<std::string, engine::Vars> overrides;
    std::unordered_map<std::string, float> scroll_offsets;
    std::unordered_map<std::string, int> radio_selection;

    std::vector<binding_write> apply(const frame& scene, const input_event& event);
    void prune(const std::unordered_set<std::string>& previous, const std::unordered_set<std::string>& live);
    void set(std::string_view path, std::string_view key, value data);
    std::vector<std::string> external_write(std::string_view name, std::string_view collection = {});

  private:
    std::unordered_map<int, std::string> pressed;
    std::unordered_map<std::string, binding_write> local_writes;
    const value* get(const control& node, std::string_view key) const;
    std::optional<binding_write> write(const control& node, std::string_view key, value data);
};

}
