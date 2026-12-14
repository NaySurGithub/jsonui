# jsonui

An embeddable C++ library for Minecraft Bedrock JSON UI. Load resource packs, instantiate control templates, evaluate bindings and animations, and render a graphics-API-independent UI scene.

## Build

Requires CMake 3.28+ (3.31+ for the standalone Glaze build), a C++23 compiler, and [Glaze](https://github.com/stephenberry/glaze). CMake fetches Glaze automatically, or accepts a local checkout through `JSONUI_GLAZE_SOURCE_DIR`.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
```

```cmake
add_subdirectory(jsonui)
target_link_libraries(MyApplication PRIVATE jsonui::jsonui)
```

## Usage

```cpp
#include <jsonui/jsonui.hpp>

int main() {
    jsonui::context ui;
    if (!ui.load_pack("resource_pack"))
        return 1;

    auto screen = ui.create<"hud.hud_screen">();
    screen.set(
        jsonui::arg<"#player_name">("Steve"),
        jsonui::arg<"#health">(20)
    );

    const auto& frame = screen.layout({320, 180});
}
```

Supply the bindings and custom renderers expected by the selected resource pack. The example binding names are illustrative. Pack stacks are ordered highest priority first. Use `set_collection_rows` for persistent row identities and `take_animation_notifications` for authored animation events.

## Preview

```sh
./build/jsonui-inspect examples/demo demo.widgets 320 180
```

The browser preview uses Conduit and Emscripten. In repository Settings > Pages, select GitHub Actions as the publishing source, then run the web preview workflow. Pages must be enabled by a repository administrator before deployment. The editor starts with a standalone JSON UI document. Monaco provides JSON validation, syntax highlighting, snippets, and completion for controls, bindings, and indexed texture paths. The preview uses Minecraft bitmap glyphs, prefers imported Bedrock fonts, and retrieves official Minecraft bitmap sheets when the Bedrock assets do not include a font. Textures are fetched on demand. Imported textures, resource packs, and vanilla UI templates are optional. Source edits compile live without overwriting the last valid preview. Set `JSONUI_CONDUIT_REF` to pin the Conduit revision.

```sh
emcmake cmake -S . -B build-web -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DJSONUI_BUILD_WEB_PREVIEW=ON -DJSONUI_BUILD_TESTS=OFF \
  -DJSONUI_BUILD_TOOLS=OFF -DJSONUI_CONDUIT_SOURCE_DIR=/path/to/conduit
cmake --build build-web --parallel 2
npm --prefix tools/preview install
node tools/preview/build-editor.mjs build-web/site
python3 -m http.server 8080 --directory build-web/site
```

jsonui is an independent implementation under development. Full native parity is not yet established; game-specific controls and font metrics require host integration. No proprietary game assets are distributed.

## License

[MIT](LICENSE)
