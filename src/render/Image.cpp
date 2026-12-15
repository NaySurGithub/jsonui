#include <jsonui/detail/FileIo.hpp>
#include <jsonui/image.hpp>

#include <cstring>
#include <fstream>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_TGA
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 16384
#include <stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace jsonui {

std::optional<image> decode_image(std::span<const std::uint8_t> bytes) {
    if (bytes.empty() || bytes.size() > 0x7fffffff)
        return std::nullopt;
    int w = 0, h = 0, channels = 0;
    auto* data = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &channels, 4);
    if (!data)
        return std::nullopt;
    image out;
    out.width = w;
    out.height = h;
    out.rgba.assign(data, data + std::size_t(w) * std::size_t(h) * 4);
    stbi_image_free(data);
    return out;
}

std::optional<image> load_image(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return std::nullopt;
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return decode_image(bytes);
}

std::vector<std::uint8_t> encode_png(const image& source) {
    std::vector<std::uint8_t> out;
    if (source.empty())
        return out;
    stbi_write_png_to_func(
        [](void* context, void* data, int size) {
            auto* target = static_cast<std::vector<std::uint8_t>*>(context);
            const auto* bytes = static_cast<const std::uint8_t*>(data);
            target->insert(target->end(), bytes, bytes + size);
        },
        &out, source.width, source.height, 4, source.rgba.data(), source.width * 4);
    return out;
}

bool save_png(const std::filesystem::path& path, const image& source) {
    const auto bytes = encode_png(source);
    if (bytes.empty())
        return false;
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(out);
}

}
