#include "jsonui/detail/UiExpr.hpp"

#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <unordered_map>

namespace jsonui::engine {
namespace {
using Value = json::Value;
constexpr size_t max_source = 65536;
constexpr size_t max_instructions = 1024;
constexpr size_t max_depth = 64;
constexpr size_t max_strings = 1024 * 1024;

enum class Op {
    literal,
    binding,
    variable,
    negate,
    logical_not,
    add,
    subtract,
    multiply,
    divide,
    modulo,
    equal,
    not_equal,
    less,
    less_equal,
    greater,
    greater_equal,
    logical_and,
    logical_or
};

struct Instruction {
    Op op;
    Value operand;
};

using Program = std::vector<Instruction>;

bool name_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.';
}

class Compiler {
  public:
    explicit Compiler(std::string_view text) : text_(text) {
    }

    std::shared_ptr<const Program> compile() {
        if (text_.size() > max_source || !expression(0, 0))
            return {};
        space();

        while (pos_ < text_.size() && text_[pos_] == ')') {
            ++pos_;
            space();
        }
        if (pos_ != text_.size())
            return {};
        return std::make_shared<const Program>(std::move(program_));
    }

  private:
    struct Operator {
        std::string_view token;
        Op op;
        int precedence;
        bool word;
    };

    static constexpr Operator operators[] = {
        {"or", Op::logical_or, 1, true},   {"||", Op::logical_or, 1, false},
        {"and", Op::logical_and, 2, true}, {"&&", Op::logical_and, 2, false},
        {"==", Op::equal, 3, false},       {"!=", Op::not_equal, 3, false},
        {"<=", Op::less_equal, 3, false},  {">=", Op::greater_equal, 3, false},
        {"=", Op::equal, 3, false},        {"<", Op::less, 3, false},
        {">", Op::greater, 3, false},      {"+", Op::add, 4, false},
        {"-", Op::subtract, 4, false},     {"*", Op::multiply, 5, false},
        {"/", Op::divide, 5, false},       {"%", Op::modulo, 5, false}};
    std::string_view text_;
    size_t pos_ = 0;
    Program program_;

    void space() {
        while (pos_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[pos_])))
            ++pos_;
    }

    bool match(std::string_view token, bool word = false) {
        space();
        if (!text_.substr(pos_).starts_with(token))
            return false;
        const auto end = pos_ + token.size();
        if (word && end < text_.size() && name_char(text_[end]))
            return false;
        pos_ = end;
        return true;
    }

    bool emit(Op op, Value operand = {}) {
        if (program_.size() >= max_instructions)
            return false;
        program_.push_back({op, std::move(operand)});
        return true;
    }

    bool expression(int precedence, size_t depth) {
        if (depth > max_depth || !primary(depth))
            return false;
        for (;;) {
            space();
            const Operator* found = nullptr;
            const auto before = pos_;
            for (const auto& op : operators) {
                if (match(op.token, op.word)) {
                    found = &op;
                    break;
                }
            }
            if (!found || found->precedence < precedence) {
                pos_ = before;
                return true;
            }
            if (!expression(found->precedence + 1, depth + 1) || !emit(found->op))
                return false;
        }
    }

    bool primary(size_t depth) {
        if (depth > max_depth)
            return false;
        if (match("not", true) || match("!"))
            return primary(depth + 1) && emit(Op::logical_not);
        if (match("-"))
            return primary(depth + 1) && emit(Op::negate);
        if (match("+"))
            return primary(depth + 1);
        if (match("("))
            return expression(0, depth + 1) && match(")");
        space();
        if (pos_ == text_.size())
            return false;
        const char c = text_[pos_];
        if (c == '\'' || c == '"') {
            ++pos_;
            std::string literal;
            while (pos_ < text_.size() && text_[pos_] != c) {
                char next = text_[pos_++];
                if (next == '\\' && pos_ < text_.size() && (text_[pos_] == c || text_[pos_] == '\\'))
                    next = text_[pos_++];
                literal += next;
            }
            if (pos_ == text_.size())
                return false;
            ++pos_;
            return emit(Op::literal, Value(std::move(literal)));
        }
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '.') {

            const std::string remaining(text_.substr(pos_));
            char* end = nullptr;
            const double n = std::strtod(remaining.c_str(), &end);
            if (end == remaining.c_str() || !std::isfinite(n))
                return false;
            pos_ += static_cast<size_t>(end - remaining.c_str());
            return emit(Op::literal, Value(n));
        }
        if (c == '#' || c == '$') {
            const auto start = pos_++;
            while (pos_ < text_.size() && name_char(text_[pos_]))
                ++pos_;
            return pos_ > start + 1 && emit(c == '#' ? Op::binding : Op::variable,
                                            Value(std::string(text_.substr(start, pos_ - start))));
        }
        if (match("true", true))
            return emit(Op::literal, Value(true));
        if (match("false", true))
            return emit(Op::literal, Value(false));
        if (match("null", true))
            return emit(Op::literal);
        const auto start = pos_;
        while (pos_ < text_.size() && name_char(text_[pos_]))
            ++pos_;
        return pos_ != start && emit(Op::literal, Value(std::string(text_.substr(start, pos_ - start))));
    }
};

struct Interpreter {
    static long long SafeInteger(double value) {
        const double limit = std::ldexp(1.0, 63);
        return std::isfinite(value) && value >= -limit && value < limit ? static_cast<long long>(value) : 0;
    }

    static std::string Format(const std::string& fmt, const json::Value& value) {
        std::string out;
        for (size_t i = 0; i < fmt.size(); i++) {
            if (fmt[i] != '%' || i + 1 >= fmt.size()) {
                out += fmt[i];
                continue;
            }
            if (fmt[i + 1] == '%') {
                out += '%';
                i++;
                continue;
            }
            size_t j = i + 1;
            while (j < fmt.size() && std::strchr("-+ #0123456789.", fmt[j]))
                j++;
            if (j >= fmt.size())
                break;
            const std::string spec = fmt.substr(i, j - i + 1);
            const char conv = fmt[j];
            if (j - i > 8)
                break;
            char buf[512]{};
            if (conv == 's') {
                const std::string text = value.IsString() ? value.StringOrEmpty()
                                         : value.IsNull() ? std::string()
                                                          : value.Dump();
                std::snprintf(buf, sizeof(buf), spec.c_str(), text.c_str());
            } else if (conv == 'd' || conv == 'i') {
                std::snprintf(buf, sizeof(buf), (spec.substr(0, spec.size() - 1) + "lld").c_str(),
                              SafeInteger(AsNumber(value)));
            } else if (conv == 'f' || conv == 'g' || conv == 'e') {
                std::snprintf(buf, sizeof(buf), spec.c_str(), AsNumber(value));
            } else {
                buf[0] = 0;
            }
            out += buf;
            i = j;
        }
        return out;
    }

    static bool Equal(const json::Value& a, const json::Value& b) {
        if (a.IsNumber() && b.IsNumber())
            return a.NumberOr() == b.NumberOr();
        if (a.IsBool() && b.IsBool())
            return a.BoolOr() == b.BoolOr();
        if (a.IsString() && b.IsString())
            return a.StringOrEmpty() == b.StringOrEmpty();
        if (a.IsNull() && b.IsNull())
            return true;
        if (a.IsNull() || b.IsNull())
            return false;
        return a.Dump() == b.Dump();
    }

    static double AsNumber(const json::Value& v) {
        if (v.IsNumber())
            return v.NumberOr();
        if (v.IsBool())
            return v.BoolOr() ? 1.0 : 0.0;
        if (v.IsString())
            return std::atof(v.StringOrEmpty().c_str());
        return 0.0;
    }

    static std::string Text(const Value& value) {
        return value.IsString() ? value.StringOrEmpty() : value.IsNull() ? std::string{} : value.Dump();
    }

    static Value Binary(Op op, const Value& a, const Value& b) {
        switch (op) {
        case Op::add:
            if (a.IsString() || b.IsString())
                return Value(Text(a) + Text(b));
            return Value(AsNumber(a) + AsNumber(b));
        case Op::subtract:
            if (a.IsString()) {
                const auto cut = Text(b);
                if (cut.empty())
                    return a;
                std::string result;
                size_t begin = 0;
                for (auto at = a.StringOrEmpty().find(cut); at != std::string::npos;
                     at = a.StringOrEmpty().find(cut, begin)) {
                    result.append(a.StringOrEmpty(), begin, at - begin);
                    begin = at + cut.size();
                }
                result.append(a.StringOrEmpty(), begin);
                return Value(std::move(result));
            }
            return Value(AsNumber(a) - AsNumber(b));
        case Op::multiply:
            if (a.IsString() && a.StringOrEmpty().contains('%'))
                return Value(Format(a.StringOrEmpty(), b));
            if (!a.IsString() && b.IsString())
                return a;
            return Value(AsNumber(a) * AsNumber(b));
        case Op::divide:
            if (a.IsString()) {
                const auto needle = b.IsNumber() ? std::string{} : Text(b);
                if (needle.empty())
                    return Value(a.StringOrEmpty().empty() ? 1 : 0);
                int count = 0;
                for (size_t at = 0; (at = a.StringOrEmpty().find(needle, at)) != std::string::npos;
                     at += needle.size())
                    ++count;
                return Value(count);
            }
            if (b.IsString())
                return Value(0);
            return AsNumber(b) == 0 ? a : Value(AsNumber(a) / AsNumber(b));
        case Op::modulo:
            return Value(AsNumber(b) == 0 ? 0 : std::fmod(AsNumber(a), AsNumber(b)));
        case Op::equal:
            return Value(Equal(a, b));
        case Op::not_equal:
            return Value(!Equal(a, b));
        case Op::less:
            return Value(AsNumber(a) < AsNumber(b));
        case Op::less_equal:
            return Value(AsNumber(a) <= AsNumber(b));
        case Op::greater:
            return Value(AsNumber(a) > AsNumber(b));
        case Op::greater_equal:
            return Value(AsNumber(a) >= AsNumber(b));
        case Op::logical_and:
            return Value(Truthy(a) && Truthy(b));
        case Op::logical_or:
            return Value(Truthy(a) || Truthy(b));
        default:
            return {};
        }
    }

    static bool Run(const Program& program, const ExprEnv& env, Value& out) {
        std::vector<Value> stack;
        stack.reserve(16);
        size_t copied = 0;
        for (const auto& instruction : program) {
            Value next;
            switch (instruction.op) {
            case Op::literal:
                next = instruction.operand;
                break;
            case Op::binding:
                if (env.binding)
                    env.binding(instruction.operand.StringOrEmpty(), next);
                break;
            case Op::variable:
                if (env.variable)
                    env.variable(instruction.operand.StringOrEmpty(), next);
                break;
            case Op::negate:
            case Op::logical_not:
                if (stack.empty())
                    return false;
                next = instruction.op == Op::negate ? Value(-AsNumber(stack.back()))
                                                    : Value(!Truthy(stack.back()));
                stack.pop_back();
                break;
            default:
                if (stack.size() < 2)
                    return false;
                next = Binary(instruction.op, stack[stack.size() - 2], stack.back());
                stack.pop_back();
                stack.pop_back();
                break;
            }
            if (next.IsNumber() && !std::isfinite(next.NumberOr()))
                return false;
            if (next.IsString() && (next.StringOrEmpty().size() > max_source ||
                                    (copied += next.StringOrEmpty().size()) > max_strings))
                return false;
            stack.push_back(std::move(next));
        }
        if (stack.size() != 1)
            return false;
        out = std::move(stack.back());
        return true;
    }
};
}

bool IsExpression(std::string_view text) {
    size_t a = 0, b = text.size();
    while (a < b && std::isspace(static_cast<unsigned char>(text[a])))
        a++;
    while (b > a && std::isspace(static_cast<unsigned char>(text[b - 1])))
        b--;
    return b - a >= 2 && text[a] == '(' && text[b - 1] == ')';
}

bool UsesBindings(std::string_view text) {
    char quote = 0;
    for (const char c : text) {
        if (quote) {
            if (c == quote)
                quote = 0;
            continue;
        }
        if (c == '\'' || c == '"') {
            quote = c;
            continue;
        }
        if (c == '#' || c == '$')
            return true;
    }
    return false;
}

bool Truthy(const json::Value& v) {
    switch (v.GetType()) {
    case json::Value::Type::Bool:
        return v.BoolOr();
    case json::Value::Type::Number:
        return v.NumberOr() != 0.0;

    case json::Value::Type::String:
        return !v.StringOrEmpty().empty() && v.StringOrEmpty() != "false" && v.StringOrEmpty() != "0" &&
               v.StringOrEmpty()[0] != '$';
    case json::Value::Type::Array:
        return !v.ArrayOrEmpty().empty();
    case json::Value::Type::Object:
        return !v.ObjectOrEmpty().empty();
    default:
        return false;
    }
}

bool EvalExpression(std::string_view text, const ExprEnv& env, json::Value& out) {
    out = {};
    if (text.size() > max_source)
        return false;

    thread_local std::unordered_map<std::string, std::shared_ptr<const Program>> cache;
    std::shared_ptr<const Program> program;
    if (text.size() <= 1024) {
        const auto key = std::string(text);
        if (auto it = cache.find(key); it != cache.end())
            program = it->second;
        else {
            program = Compiler(text).compile();
            if (cache.size() >= 4096)
                cache.clear();
            cache.emplace(key, program);
        }
    } else
        program = Compiler(text).compile();
    return program && Interpreter::Run(*program, env, out);
}

std::vector<std::string> ChatVisibilityRules(const std::vector<json::Value>& bindings) {
    std::unordered_map<std::string, std::string> locals;
    std::vector<std::string> rules;
    for (const auto& b : bindings) {
        const auto* target = b.Find("target_property_name");
        const auto* expr = b.Find("source_property_name");
        if (!target || !target->IsString() || !expr || !expr->IsString() || b.Find("source_control_name"))
            continue;
        std::string expanded;
        char quote = 0;
        for (size_t i = 0; i < expr->StringOrEmpty().size();) {
            const char c = expr->StringOrEmpty()[i];
            if (quote) {
                expanded += c;
                if (c == quote)
                    quote = 0;
                ++i;
                continue;
            }
            if (c == '\'' || c == '"') {
                quote = c;
                expanded += c;
                ++i;
                continue;
            }
            if (c == '#') {
                size_t end = i + 1;
                while (end < expr->StringOrEmpty().size() &&
                       (std::isalnum(static_cast<unsigned char>(expr->StringOrEmpty()[end])) ||
                        expr->StringOrEmpty()[end] == '_'))
                    ++end;
                const std::string key = expr->StringOrEmpty().substr(i, end - i);
                const auto it = locals.find(key);
                expanded += it == locals.end() ? key : "(" + it->second + ")";
                i = end;
                continue;
            }
            expanded += c;
            ++i;
        }
        if (expanded.size() > 8192)
            continue;
        if (target->StringOrEmpty() == "#visible") {
            if (expanded.contains("#text") || expanded.contains("#chat_text"))
                rules.push_back(std::move(expanded));
        } else
            locals.insert_or_assign(target->StringOrEmpty(), std::move(expanded));
    }
    return rules;
}

bool ChatMessageVisible(const std::vector<std::string>& expressions, const std::string& message) {
    for (const auto& expression : expressions) {
        bool unknown = false;
        ExprEnv env;
        env.binding = [&](const std::string& name, json::Value& out) {
            if (name == "#text" || name == "#chat_text") {
                out = json::Value(message);
                return true;
            }
            if (name == "#chat_visible" || name == "#visible") {
                out = json::Value(true);
                return true;
            }
            unknown = true;
            return false;
        };
        json::Value out;
        if (EvalExpression(expression, env, out) && !unknown && !Truthy(out))
            return false;
    }
    return true;
}

}
