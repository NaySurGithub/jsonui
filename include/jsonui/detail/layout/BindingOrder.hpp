#pragma once

#include <cstddef>
#include <vector>

namespace jsonui::engine {
struct Node;

namespace layout {
std::vector<std::size_t> ChildBindingOrder(const Node& node);
std::vector<std::size_t> PropertyBindingOrder(const Node& node);
}
}
