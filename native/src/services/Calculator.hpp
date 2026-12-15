#pragma once

#include <string>

namespace dn {

struct CalcResult {
    bool valid = false;
    std::string expr;
    double value = 0.0;
    std::string formatted;
    std::string extra;
};

// Engineering math expression evaluator ported from services/Calculator.qml.
// Supports +, -, *, /, %, ^, unary +/-, factorial (!), degrees (°),
// parentheses, constants (pi, e), and functions (sin, cos, tan, asin, acos, atan,
// sqrt, cbrt, abs, ln, log, log2, log10, exp, floor, ceil, round).
class Calculator {
public:
    static CalcResult evaluate(const std::string& input);
    static void copyToClipboard(const std::string& text);
    static bool runSelfTest();
};

} // namespace dn
