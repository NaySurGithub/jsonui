#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <jsonui/assets.hpp>
#include <stdexcept>

namespace fs = std::filesystem;

namespace {
struct fixture {
    fs::path root =
        fs::temp_directory_path() /
        ("jsonui-assets-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    ~fixture() {
        std::error_code error;
        fs::remove_all(root, error);
    }

    void write(const fs::path& relative, std::string_view text) const {
        const auto path = root / relative;
        fs::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary);
        out.write(text.data(), text.size());
        if (!out)
            throw std::runtime_error("Could not write asset fixture");
    }

    void png(const fs::path& relative, unsigned char w, unsigned char h) const {
        const std::array<unsigned char, 24> header{137, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13,
                                                   'I', 'H', 'D', 'R', 0,  0,  0,  w,  0, 0, 0, h};
        write(relative, {reinterpret_cast<const char*>(header.data()), header.size()});
    }
};

void check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}
}

int main() {
    fixture f;
    f.png("base/textures/ui/panel.png", 16, 16);
    f.png("top/textures/ui/panel.png", 32, 8);
    f.write("base/textures/ui/panel.json", R"({"nineslice_size":2,"base_size":[16,16]})");
    f.write("base/texts/en_US.lang", "hello=Hello\nother=Fallback\n");
    f.write("base/texts/fr_FR.lang", "hello=Bonjour\n");
    f.write("top/texts/fr_FR.lang", "hello=Salut\t# note\r\n");
    jsonui::assets pack({f.root / "top", f.root / "base"});
    auto texture = pack.texture("textures/ui/panel");
    check(texture && texture->width == 32 && texture->height == 8, "Overlay image precedence");
    check(texture->metadata.nine && texture->metadata.slice[0] == 2, "Independent metadata inheritance");
    check(!pack.resolve("../base/textures/ui/panel.png"), "Reject traversal");
    check(!pack.resolve((f.root / "base/textures/ui/panel.png").string()), "Reject absolute path");
    check(!pack.texture("textures/ui/missing"), "Missing texture");
    pack.load_language("fr_FR");
    check(pack.localize("hello") == "Salut", "Locale overlay precedence");
    check(pack.localize("other") == "Fallback", "English fallback");
    check(pack.localize("unknown") == "unknown", "Unknown key fallback");
    f.png("top/textures/ui/panel.png", 64, 64);
    pack.invalidate();
    texture = pack.texture("textures/ui/panel");
    check(texture && texture->width == 64, "Invalidate dimensions cache");
    std::cout << "9 asset and localization checks\n";
}
