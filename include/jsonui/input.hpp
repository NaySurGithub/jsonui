#pragma once

#include <jsonui/args.hpp>

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace jsonui {
struct frame;
struct control;

enum class input_phase {
    press,
    release,
    activate,
    cancel,
    focus,
    blur,
    text,
    scroll,
    change,
    hover_enter,
    hover_leave
};
enum class focus_direction { left, right, up, down, next, previous };

struct input_event {
    input_phase phase;
    std::string path;
    std::string action;
    std::string collection;
    int index = -1;
    int pointer = 0;
    float x = 0;
    float y = 0;
    float wheel = 0;
    std::string text;
    std::string property;
    value data;
    bool erase = false;
};

class input_router {
  public:
    std::vector<input_event> press(const frame& scene, int pointer, float x, float y);
    std::vector<input_event> move(const frame& scene, int pointer, float x, float y);
    std::vector<input_event> leave();
    std::vector<input_event> release(const frame& scene, int pointer, float x, float y);
    std::vector<input_event> cancel(int pointer);
    std::vector<input_event> navigate(const frame& scene, focus_direction direction);
    std::vector<input_event> activate(const frame& scene);
    std::vector<input_event> text(const frame& scene, std::string_view text);
    std::vector<input_event> backspace(const frame& scene);
    std::vector<input_event> scroll(const frame& scene, float x, float y, float amount);
    std::vector<input_event> reconcile(const frame& scene);

    std::string_view focused() const noexcept {
        return focus_;
    }

  private:
    std::string focus_;
    std::string hover_;
    std::unordered_map<std::string, std::string> remembered_;

    enum class capture_kind { button, slider, scrollbar };

    struct capture {
        input_event event;
        float offset = 0;
        double last_value = 0;
        capture_kind kind = capture_kind::button;
    };

    std::unordered_map<int, capture> captures_;
    std::vector<input_event> focus(const frame& scene, const control* target);
    std::vector<input_event> drag(const frame& scene, capture& held, float x, float y);
};
}
