#include <iostream>
#include <jsonui/jsonui.hpp>

int main(int argc, char** argv) {
    jsonui::context ui;
    if (!ui.load_pack(argc > 1 ? argv[1] : "examples/demo"))
        return 1;
    auto screen = ui.create<"demo.main">();
    screen.set<"#caption">("Hello from jsonui");
    const auto& frame = screen.layout({320, 180});
    for (const auto& command : frame.draws) {
        const auto& control = frame.controls[command.control_index];
        std::cout << control.path << ": " << control.text << '\n';
    }
}
