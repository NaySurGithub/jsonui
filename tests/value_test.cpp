#include <jsonui/value.hpp>

#include <iostream>
#include <stdexcept>
#include <type_traits>

using jsonui::json::Value;

#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition)) {                                                                                  \
            std::cerr << "line " << __LINE__ << ": " #condition "\n";                                        \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

int main() {
    static_assert(std::is_nothrow_move_constructible_v<Value>);
    static_assert(std::is_nothrow_move_assignable_v<Value>);
    Value v;
    CHECK(v.IsNull() && v.GetType() == Value::Type::Null);
    CHECK(!v.GetIf<bool>() && !v.GetIf<double>());
    CHECK(v.ArrayOrEmpty().empty() && v.ObjectOrEmpty().empty());
    CHECK(v.StringOrEmpty().empty() && v.NumberOr(7) == 7 && v.BoolOr(true));
    v = Value(true);
    CHECK(v.IsBool() && v.BoolOr() && !v.GetIf<double>() && v.NumberOr(7) == 7);
    v = Value(42);
    CHECK(v.IsNumber() && v.NumberOr() == 42 && !v.GetIf<bool>());
    v = Value("hello");
    CHECK(v.IsString() && v.StringOrEmpty() == "hello" && v.NumberOr() == 0);
    v.Set(v.StringOrEmpty(), Value(3));
    CHECK(v.IsObject() && v.Find("hello") && v.Find("hello")->NumberOr() == 3);
    CHECK(v.StringOrEmpty().empty());
    v.Push(Value("item"));
    CHECK(v.IsArray() && v.ArrayOrEmpty().size() == 1 && v.ObjectOrEmpty().empty());
    v.As<Value::Array>().push_back(Value(false));
    CHECK(v.ArrayOrEmpty()[1].IsBool() && !v.ArrayOrEmpty()[1].BoolOr());
    bool rejected = false;
    try {
        (void)v.As<double>();
    } catch (const std::bad_variant_access&) {
        rejected = true;
    }
    CHECK(rejected);
    Value copy = v;
    copy.As<Value::Array>()[0] = Value(123);
    CHECK(copy != v && v.ArrayOrEmpty()[0].StringOrEmpty() == "item");
    std::string error;
    Value a, b;
    CHECK(Value::Parse(R"({"z":[1,true,null],"a":"text"})", a, error));
    CHECK(Value::Parse(R"({"a":"text","z":[1,true,null]})", b, error));
    CHECK(a != b && a.Equivalent(b));
    CHECK(a.ObjectOrEmpty()[0].first == "z");
    CHECK(Value::Parse(a.Dump(2), copy, error) && copy == a);
    CHECK(!Value::Parse("{", copy, error) && copy == a);
    CHECK(a.Erase("a") && !a.Has("a"));
    CHECK(a.Find("z") && a.Find("z")->IsArray());
    std::cout << "Variant values, ordered objects, type changes, copying and JSON round trips passed; "
                 "sizeof(Value)="
              << sizeof(Value) << '\n';
}
