#include <cmath>
#include <glaze/json.hpp>
#include <glaze/json/generic.hpp>
#include <jsonui/value.hpp>
#include <string>

namespace jsonui::json {
namespace {

bool normalize_trailing_commas(std::string& text) {
    bool changed = false, quoted = false, escaped = false;
    size_t comma = std::string::npos;
    char previous = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quoted) {
            if (escaped)
                escaped = false;
            else if (c == '\\')
                escaped = true;
            else if (c == '"') {
                quoted = false;
                previous = '"';
            }
            continue;
        }
        if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') {
            while (i + 1 < text.size() && text[i + 1] != '\n')
                ++i;
            continue;
        }
        if (c == '/' && i + 1 < text.size() && text[i + 1] == '*') {
            auto end = text.find("*/", i + 2);
            if (end == std::string::npos)
                return false;
            i = end + 1;
            continue;
        }
        if (c == ' ' || c == '\r' || c == '\n' || c == '\t')
            continue;
        if ((c == '}' || c == ']') && comma != std::string::npos && previous == ',') {
            text[comma] = ' ';
            changed = true;
        }
        if (c == ',') {
            comma = previous != '{' && previous != '[' && previous != ',' && previous != ':'
                        ? i
                        : std::string::npos;
        } else
            comma = std::string::npos;
        if (c == '"') {
            quoted = true;
            escaped = false;
        }
        previous = c;
    }
    return changed;
}

Value convert(glz::generic& in) {
    if (in.is_boolean())
        return Value(in.get<bool>());
    if (in.is_number())
        return Value(in.get<double>());
    if (in.is_string())
        return Value(std::move(in.get<std::string>()));
    if (in.is_array()) {
        auto value = Value::MakeArray();
        auto& items = in.get_array();
        value.array.reserve(items.size());
        for (auto& child : items)
            value.array.push_back(convert(child));
        return value;
    }
    if (in.is_object()) {
        auto value = Value::MakeObject();
        auto& items = in.get_object();
        value.object.reserve(items.size());
        for (auto& [key, child] : items)
            value.object.emplace_back(key, convert(child));
        return value;
    }
    return {};
}

struct pack_opts : glz::opts {
    bool validate_trailing_whitespace = true;
};

constexpr pack_opts options{glz::opts{.comments = true}};
}

bool Value::Parse(std::string_view text, Value& out, std::string& error) {
    error.clear();
    if (text.starts_with("\xef\xbb\xbf"))
        text.remove_prefix(3);
    std::string buffer(text);
    glz::generic root;
    auto ec = glz::read<options>(root, buffer);
    if (ec && normalize_trailing_commas(buffer)) {
        root = glz::generic{};
        ec = glz::read<options>(root, buffer);
    }
    if (ec) {
        error = glz::format_error(ec, buffer);
        return false;
    }
    out = convert(root);
    return true;
}
}
