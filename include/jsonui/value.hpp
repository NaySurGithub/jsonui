#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace jsonui::json {
class Value {
  public:
    enum class Type : uint8_t { Null, Bool, Number, String, Array, Object };

    using Array = std::vector<Value>;
    using Object = std::vector<std::pair<std::string, Value>>;

    Value() = default;

    explicit Value(bool v) : storage_(v) {
    }

    explicit Value(double v) : storage_(v) {
    }

    explicit Value(int v) : storage_(static_cast<double>(v)) {
    }

    explicit Value(std::string v) : storage_(std::move(v)) {
    }

    explicit Value(const char* v) : storage_(std::string(v)) {
    }

    explicit Value(Array v) : storage_(std::move(v)) {
    }

    explicit Value(Object v) : storage_(std::move(v)) {
    }

    static Value MakeArray() {
        return Value(Array{});
    }

    static Value MakeObject() {
        return Value(Object{});
    }

    Type GetType() const noexcept {
        return storage_.valueless_by_exception() ? Type::Null : static_cast<Type>(storage_.index());
    }

    bool IsNull() const noexcept {
        return GetType() == Type::Null;
    }

    bool IsBool() const noexcept {
        return std::holds_alternative<bool>(storage_);
    }

    bool IsNumber() const noexcept {
        return std::holds_alternative<double>(storage_);
    }

    bool IsString() const noexcept {
        return std::holds_alternative<std::string>(storage_);
    }

    bool IsArray() const noexcept {
        return std::holds_alternative<Array>(storage_);
    }

    bool IsObject() const noexcept {
        return std::holds_alternative<Object>(storage_);
    }

    template <class T> const T* GetIf() const noexcept {
        return std::get_if<T>(&storage_);
    }

    template <class T> T* GetIf() noexcept {
        return std::get_if<T>(&storage_);
    }

    template <class T> const T& As() const& {
        return std::get<T>(storage_);
    }

    template <class T> T& As() & {
        return std::get<T>(storage_);
    }

    const std::string& StringOrEmpty() const noexcept {
        return OrEmpty<std::string>();
    }

    const Array& ArrayOrEmpty() const noexcept {
        return OrEmpty<Array>();
    }

    const Object& ObjectOrEmpty() const noexcept {
        return OrEmpty<Object>();
    }

    double NumberOr(double fallback = 0) const noexcept {
        const auto* v = GetIf<double>();
        return v ? *v : fallback;
    }

    bool BoolOr(bool fallback = false) const noexcept {
        const auto* v = GetIf<bool>();
        return v ? *v : fallback;
    }

    std::string StringOr(const std::string& fallback) const {
        const auto* v = GetIf<std::string>();
        return v ? *v : fallback;
    }

    const Value* Find(std::string_view key) const;
    Value* Find(std::string_view key);

    bool Has(std::string_view key) const {
        return Find(key) != nullptr;
    }

    Value& Set(std::string_view key, Value value);
    bool Erase(std::string_view key);
    void Push(Value value);

    bool operator==(const Value& other) const;
    bool Equivalent(const Value& other) const;

    static bool Parse(std::string_view text, Value& out, std::string& error);
    std::string Dump(int indent = -1) const;

  private:
    using Storage = std::variant<std::monostate, bool, double, std::string, Array, Object>;
    Storage storage_;

    template <class T> const T& OrEmpty() const noexcept {
        if (const auto* v = GetIf<T>())
            return *v;
        static const T empty;
        return empty;
    }
};
}
