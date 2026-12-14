#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace jsonui {

struct animation_event {
    std::string name;
    std::string control_path;
    std::string collection;
    int index = -1;
    double time = 0;
};

struct animation_notifications {
    std::vector<animation_event> events;
    std::size_t dropped = 0;
};
}
