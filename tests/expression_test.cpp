#include <cmath>
#include <iostream>
#include <jsonui/detail/UiExpr.hpp>
using namespace jsonui;
using namespace jsonui::engine;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            std::cerr << __LINE__ << ": " #x "\n";                                                           \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

int main() {
    json::Value result;
    ExprEnv env;
    int binding = 7;
    env.binding = [&](const std::string& name, json::Value& out) {
        if (name != "#x")
            return false;
        out = json::Value(binding);
        return true;
    };
    CHECK(EvalExpression("(#x * 3 + 2)", env, result) && result.NumberOr() == 23);
    binding = 10;
    CHECK(EvalExpression("(#x * 3 + 2)", env, result) && result.NumberOr() == 32);
    CHECK(EvalExpression("(2 + 3 * 4 = 14 and not false)", env, result) && result.BoolOr());
    CHECK(EvalExpression("('banana' / 'an')", env, result) && result.NumberOr() == 2);
    CHECK(EvalExpression("('aaaaa' - 'aa')", env, result) && result.StringOrEmpty() == "a");
    CHECK(EvalExpression("(9 / 0)", env, result) && result.NumberOr() == 9);
    CHECK(EvalExpression("(2 * 'foo')", env, result) && result.NumberOr() == 2);
    CHECK(EvalExpression("('%.3s' * 'abcdef')", env, result) && result.StringOrEmpty() == "abc");
    CHECK(EvalExpression("(1e2 + .5)", env, result) && result.NumberOr() == 100.5);
    CHECK(EvalExpression("('a\\'b' + 'c')", env, result) && result.StringOrEmpty() == "a'bc");
    CHECK(!EvalExpression(std::string(100, '(') + "1" + std::string(100, ')'), env, result));
    CHECK(!EvalExpression("(1e308 * 1e308)", env, result));
    CHECK(!EvalExpression("(3 + )", env, result));
    for (int i = 0; i < 5000; ++i)
        CHECK(EvalExpression("(" + std::to_string(i) + "+#x)", env, result) &&
              result.NumberOr() == i + binding);
    std::cout << "5013 expression checks\n";
}
