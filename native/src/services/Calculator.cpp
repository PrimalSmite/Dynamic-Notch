#include "Calculator.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <limits>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace dn {

namespace {

constexpr double kPi  = 3.14159265358979323846;
constexpr double kE   = 2.71828182845904523536;
constexpr double kTau = 6.28318530717958647692;
constexpr double kPhi = 1.61803398874989484820;

enum class TokKind {
    Num, Ident, Plus, Minus, Star, Slash, Percent, Caret, Bang, LParen, RParen, Deg, Comma, End
};

struct Token {
    TokKind kind = TokKind::End;
    double num = 0.0;
    std::string text;
    bool isConst = false;
    bool isFunc = false;
    bool isRadixLit = false;
};

bool isKnownFunc(const std::string& name) {
    static const char* const kFuncs[] = {
        "sin", "cos", "tan", "tg", "cot", "ctg", "sec", "csc",
        "asin", "acos", "atan", "atg", "atan2",
        "sinh", "cosh", "tanh",
        "sqrt", "cbrt", "root",
        "ln", "lg", "log", "log10", "log2", "exp",
        "abs", "floor", "ceil", "round", "trunc", "sign",
        "deg", "rad", "fact",
        "pow", "min", "max", "gcd", "lcm", "ncr", "comb"
    };
    for (const char* f : kFuncs) {
        if (name == f) return true;
    }
    return false;
}

bool isKnownConst(const std::string& name, double& outVal) {
    if (name == "pi")  { outVal = kPi;  return true; }
    if (name == "e")   { outVal = kE;   return true; }
    if (name == "tau") { outVal = kTau; return true; }
    if (name == "phi") { outVal = kPhi; return true; }
    return false;
}

double calcFact(double x) {
    if (x < 0.0 || x > 170.0 || !std::isfinite(x) || std::fabs(x - std::round(x)) > 1e-9) {
        return std::nan("");
    }
    const int n = static_cast<int>(std::round(x));
    double acc = 1.0;
    for (int k = 2; k <= n; ++k) acc *= k;
    return acc;
}

double calcGcd(double a, double b) {
    if (!std::isfinite(a) || !std::isfinite(b)) return std::nan("");
    long long ia = std::llabs(static_cast<long long>(std::llround(a)));
    long long ib = std::llabs(static_cast<long long>(std::llround(b)));
    while (ib != 0) {
        long long t = ib;
        ib = ia % ib;
        ia = t;
    }
    return static_cast<double>(ia);
}

double calcLcm(double a, double b) {
    if (!std::isfinite(a) || !std::isfinite(b)) return std::nan("");
    if (a == 0.0 || b == 0.0) return 0.0;
    double g = calcGcd(a, b);
    if (!std::isfinite(g) || g == 0.0) return 0.0;
    return std::fabs((std::round(a) / g) * std::round(b));
}

double calcNcr(double nD, double rD) {
    if (!std::isfinite(nD) || !std::isfinite(rD)) return std::nan("");
    long long n = std::llround(nD);
    long long r = std::llround(rD);
    if (r < 0 || r > n) return 0.0;
    if (r == 0 || r == n) return 1.0;
    r = std::min(r, n - r);
    if (r > 10000) return std::numeric_limits<double>::infinity();
    double res = 1.0;
    for (long long i = 1; i <= r; ++i) {
        res = res * static_cast<double>(n - r + i) / static_cast<double>(i);
        if (!std::isfinite(res)) return res;
    }
    return std::round(res);
}

bool tokenize(const std::string& s, std::vector<Token>& out) {
    out.clear();
    std::vector<Token> raw;
    std::vector<bool> parenStack; // true when inside a function call argument list
    auto inFuncArgs = [&parenStack]() { return !parenStack.empty() && parenStack.back(); };

    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (std::isspace(c)) {
            ++i;
            continue;
        }
        // UTF-8 degree sign ° (0xC2 0xB0)
        if (c == 0xC2 && i + 1 < n && static_cast<unsigned char>(s[i + 1]) == 0xB0) {
            raw.push_back({TokKind::Deg, 0.0, "°"});
            i += 2;
            continue;
        }
        // UTF-8 π (0xCF 0x80)
        if (c == 0xCF && i + 1 < n && static_cast<unsigned char>(s[i + 1]) == 0x80) {
            raw.push_back({TokKind::Num, kPi, "pi", true, false, false});
            i += 2;
            continue;
        }
        // UTF-8 τ (0xCF 0x84)
        if (c == 0xCF && i + 1 < n && static_cast<unsigned char>(s[i + 1]) == 0x84) {
            raw.push_back({TokKind::Num, kTau, "tau", true, false, false});
            i += 2;
            continue;
        }
        // UTF-8 √ (0xE2 0x88 0x9A)
        if (c == 0xE2 && i + 2 < n && static_cast<unsigned char>(s[i + 1]) == 0x88 &&
            static_cast<unsigned char>(s[i + 2]) == 0x9A) {
            raw.push_back({TokKind::Ident, 0.0, "sqrt", false, true, false});
            i += 3;
            continue;
        }
        // UTF-8 × (0xC3 0x97), ÷ (0xC3 0xB7), − (0xE2 0x88 0x92), – (0xE2 0x80 0x93)
        if (c == 0xC3 && i + 1 < n && static_cast<unsigned char>(s[i + 1]) == 0x97) {
            raw.push_back({TokKind::Star, 0.0, "*"});
            i += 2;
            continue;
        }
        if (c == 0xC3 && i + 1 < n && static_cast<unsigned char>(s[i + 1]) == 0xB7) {
            raw.push_back({TokKind::Slash, 0.0, "/"});
            i += 2;
            continue;
        }
        if (c == 0xE2 && i + 2 < n && static_cast<unsigned char>(s[i + 1]) == 0x88 &&
            static_cast<unsigned char>(s[i + 2]) == 0x92) {
            raw.push_back({TokKind::Minus, 0.0, "-"});
            i += 3;
            continue;
        }
        if (c == 0xE2 && i + 2 < n && static_cast<unsigned char>(s[i + 1]) == 0x80 &&
            static_cast<unsigned char>(s[i + 2]) == 0x93) {
            raw.push_back({TokKind::Minus, 0.0, "-"});
            i += 3;
            continue;
        }

        const bool allowDecimalComma = !inFuncArgs();
        const bool startsDecimalComma = allowDecimalComma && c == ',' && i + 1 < n &&
                                        std::isdigit(static_cast<unsigned char>(s[i + 1]));
        if (std::isdigit(c) || c == '.' || startsDecimalComma) {
            size_t start = i;
            if (c == '0' && i + 1 < n && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
                i += 2;
                while (i < n && std::isxdigit(static_cast<unsigned char>(s[i]))) ++i;
                if (i == start + 2) return false;
                double v = static_cast<double>(std::strtoull(s.substr(start + 2, i - start - 2).c_str(), nullptr, 16));
                raw.push_back({TokKind::Num, v, s.substr(start, i - start), false, false, true});
                continue;
            }
            if (c == '0' && i + 1 < n && (s[i + 1] == 'b' || s[i + 1] == 'B')) {
                i += 2;
                while (i < n && (s[i] == '0' || s[i] == '1')) ++i;
                if (i == start + 2) return false;
                double v = static_cast<double>(std::strtoull(s.substr(start + 2, i - start - 2).c_str(), nullptr, 2));
                raw.push_back({TokKind::Num, v, s.substr(start, i - start), false, false, true});
                continue;
            }
            bool dot = false;
            std::string numStr;
            while (i < n) {
                char ch = s[i];
                if (std::isdigit(static_cast<unsigned char>(ch))) {
                    numStr.push_back(ch);
                    ++i;
                } else if (!dot && (ch == '.' || (allowDecimalComma && ch == ',' && i + 1 < n &&
                                                  std::isdigit(static_cast<unsigned char>(s[i + 1]))))) {
                    dot = true;
                    numStr.push_back('.');
                    ++i;
                } else {
                    break;
                }
            }
            if (numStr == "." || numStr.empty()) return false;
            if (i < n && (s[i] == 'e' || s[i] == 'E') && i + 1 < n &&
                (std::isdigit(static_cast<unsigned char>(s[i + 1])) ||
                 ((s[i + 1] == '+' || s[i + 1] == '-') && i + 2 < n &&
                  std::isdigit(static_cast<unsigned char>(s[i + 2]))))) {
                numStr.push_back(s[i++]);
                if (s[i] == '+' || s[i] == '-') numStr.push_back(s[i++]);
                while (i < n && std::isdigit(static_cast<unsigned char>(s[i]))) numStr.push_back(s[i++]);
            }
            char* end = nullptr;
            double v = std::strtod(numStr.c_str(), &end);
            if (!end || end != numStr.c_str() + numStr.size()) return false;
            raw.push_back({TokKind::Num, v, numStr});
            continue;
        }

        if (std::isalpha(c) || c == '_') {
            size_t start = i;
            while (i < n && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_')) ++i;
            std::string id = s.substr(start, i - start);
            std::transform(id.begin(), id.end(), id.begin(),
                           [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            size_t look = i;
            while (look < n && std::isspace(static_cast<unsigned char>(s[look]))) ++look;
            bool followedByLParen = (look < n && s[look] == '(');

            double constVal = 0.0;
            if (id == "mod") {
                raw.push_back({TokKind::Percent, 0.0, "%"});
            } else if (id == "deg" && !followedByLParen) {
                raw.push_back({TokKind::Deg, 0.0, "°"});
            } else if (isKnownConst(id, constVal)) {
                raw.push_back({TokKind::Num, constVal, id, true, false, false});
            } else if (isKnownFunc(id)) {
                raw.push_back({TokKind::Ident, 0.0, id, false, true, false});
            } else {
                return false;
            }
            continue;
        }

        switch (c) {
            case '+': raw.push_back({TokKind::Plus, 0, "+"}); break;
            case '-': raw.push_back({TokKind::Minus, 0, "-"}); break;
            case '*':
                if (i + 1 < n && s[i + 1] == '*') {
                    raw.push_back({TokKind::Caret, 0, "^"});
                    ++i;
                } else {
                    raw.push_back({TokKind::Star, 0, "*"});
                }
                break;
            case '/':
            case ':': raw.push_back({TokKind::Slash, 0, "/"}); break;
            case '%': raw.push_back({TokKind::Percent, 0, "%"}); break;
            case '^': raw.push_back({TokKind::Caret, 0, "^"}); break;
            case '!': raw.push_back({TokKind::Bang, 0, "!"}); break;
            case '(': {
                bool isCall = (!raw.empty() && raw.back().isFunc);
                parenStack.push_back(isCall);
                raw.push_back({TokKind::LParen, 0, "("});
                break;
            }
            case ')':
                if (!parenStack.empty()) parenStack.pop_back();
                raw.push_back({TokKind::RParen, 0, ")"});
                break;
            case ',':
            case ';': raw.push_back({TokKind::Comma, 0, ","}); break;
            default: return false;
        }
        ++i;
    }

    // Implicit multiplication: 2pi, 2(3+4), (1+2)(3+4), 2sin(30°), 90° cos(0)
    out.reserve(raw.size() + 4);
    for (const auto& cur : raw) {
        if (!out.empty()) {
            const auto& prev = out.back();
            bool prevIsVal = (prev.kind == TokKind::Num || prev.kind == TokKind::RParen ||
                              prev.kind == TokKind::Bang || prev.kind == TokKind::Deg);
            bool curStartsVal = (cur.kind == TokKind::Num || cur.kind == TokKind::LParen || cur.isFunc);
            if (prevIsVal && curStartsVal) {
                out.push_back({TokKind::Star, 0.0, "*"});
            }
        }
        out.push_back(cur);
    }
    out.push_back({TokKind::End, 0, ""});
    return true;
}

class Parser {
public:
    explicit Parser(const std::vector<Token>& toks) : toks_(toks) {}

    bool parse(double& out) {
        if (!parseAdd(out)) return false;
        return cur().kind == TokKind::End && std::isfinite(out);
    }

private:
    static constexpr int kMaxDepth = 128;

    const Token& cur() const { return toks_[pos_]; }
    void adv() { if (pos_ + 1 < toks_.size()) ++pos_; }

    bool parseAdd(double& out) {
        if (++depth_ > kMaxDepth) { --depth_; return false; }
        bool ok = false;
        if (parseMul(out)) {
            ok = true;
            while (cur().kind == TokKind::Plus || cur().kind == TokKind::Minus) {
                TokKind op = cur().kind;
                adv();
                double rhs = 0.0;
                if (!parseMul(rhs)) { ok = false; break; }
                out = (op == TokKind::Plus) ? (out + rhs) : (out - rhs);
            }
        }
        --depth_;
        return ok;
    }

    bool parseMul(double& out) {
        if (!parseUnary(out)) return false;
        while (cur().kind == TokKind::Star || cur().kind == TokKind::Slash || cur().kind == TokKind::Percent) {
            TokKind op = cur().kind;
            adv();
            double rhs = 0.0;
            if (!parseUnary(rhs)) return false;
            if (op == TokKind::Star) out *= rhs;
            else if (op == TokKind::Slash) {
                if (rhs == 0.0) return false;
                out /= rhs;
            } else {
                if (rhs == 0.0) return false;
                out = std::fmod(out, rhs);
            }
        }
        return true;
    }

    bool parseUnary(double& out) {
        if (cur().kind == TokKind::Plus) {
            adv();
            return parseUnary(out);
        }
        if (cur().kind == TokKind::Minus) {
            if (++depth_ > kMaxDepth) { --depth_; return false; }
            adv();
            bool ok = parseUnary(out);
            --depth_;
            if (!ok) return false;
            out = -out;
            return true;
        }
        return parsePow(out);
    }

    bool parsePow(double& out) {
        if (!parsePostfix(out)) return false;
        if (cur().kind == TokKind::Caret) {
            adv();
            double exp = 0.0;
            if (!parseUnary(exp)) return false;
            out = std::pow(out, exp);
        }
        return true;
    }

    bool parsePostfix(double& out) {
        if (!parsePrimary(out)) return false;
        while (cur().kind == TokKind::Bang || cur().kind == TokKind::Deg) {
            if (cur().kind == TokKind::Deg) {
                adv();
                out = out * kPi / 180.0;
            } else {
                adv();
                out = calcFact(out);
                if (!std::isfinite(out)) return false;
            }
        }
        return true;
    }

    bool parsePrimary(double& out) {
        if (cur().kind == TokKind::Num) {
            out = cur().num;
            adv();
            return true;
        }
        if (cur().kind == TokKind::LParen) {
            adv();
            if (!parseAdd(out)) return false;
            // Allow live calculation before closing parenthesis is typed
            if (cur().kind == TokKind::RParen) adv();
            return true;
        }
        if (cur().kind == TokKind::Ident && cur().isFunc) {
            std::string name = cur().text;
            adv();
            std::vector<double> args;
            if (cur().kind == TokKind::LParen) {
                adv();
                if (cur().kind != TokKind::RParen && cur().kind != TokKind::End) {
                    double a = 0.0;
                    if (!parseAdd(a)) return false;
                    args.push_back(a);
                    while (cur().kind == TokKind::Comma) {
                        adv();
                        double next = 0.0;
                        if (!parseAdd(next)) return false;
                        args.push_back(next);
                    }
                }
                // Allow live calculation before closing parenthesis is typed
                if (cur().kind == TokKind::RParen) adv();
            } else {
                // Support parenthesis-less notation: `sin 30°`, `cos pi`, `sqrt 16`, `sin -30°`
                double a = 0.0;
                if (!parseUnary(a)) return false;
                args.push_back(a);
            }
            if (!applyFunc(name, args, out)) return false;
            return std::isfinite(out);
        }
        return false;
    }

    static bool applyFunc(const std::string& fn, const std::vector<double>& args, double& out) {
        if (args.empty()) return false;
        const double a = args[0];
        const bool hasB = args.size() > 1;
        const double b = hasB ? args[1] : 0.0;

        if (fn == "sin") { out = std::sin(a); return true; }
        if (fn == "cos") { out = std::cos(a); return true; }
        if (fn == "tan" || fn == "tg") {
            if (std::fabs(std::cos(a)) < 1e-12) return false;
            out = std::tan(a);
            return true;
        }
        if (fn == "cot" || fn == "ctg") {
            if (std::fabs(std::sin(a)) < 1e-12) return false;
            out = std::cos(a) / std::sin(a);
            return true;
        }
        if (fn == "sec") {
            double c = std::cos(a);
            if (std::fabs(c) < 1e-12) return false;
            out = 1.0 / c;
            return true;
        }
        if (fn == "csc") {
            double s = std::sin(a);
            if (std::fabs(s) < 1e-12) return false;
            out = 1.0 / s;
            return true;
        }
        if (fn == "asin") { if (a < -1.0 || a > 1.0) return false; out = std::asin(a); return true; }
        if (fn == "acos") { if (a < -1.0 || a > 1.0) return false; out = std::acos(a); return true; }
        if (fn == "atan" || fn == "atg") { out = std::atan(a); return true; }
        if (fn == "atan2") { if (!hasB) return false; out = std::atan2(a, b); return true; }
        if (fn == "sinh") { out = std::sinh(a); return true; }
        if (fn == "cosh") { out = std::cosh(a); return true; }
        if (fn == "tanh") { out = std::tanh(a); return true; }
        if (fn == "sqrt") { if (a < 0.0) return false; out = std::sqrt(a); return true; }
        if (fn == "cbrt") { out = std::cbrt(a); return true; }
        if (fn == "root") {
            if (!hasB) { if (a < 0.0) return false; out = std::sqrt(a); return true; }
            if (a == 0.0) return false;
            out = std::pow(b, 1.0 / a);
            return true;
        }
        if (fn == "ln") { if (a <= 0.0) return false; out = std::log(a); return true; }
        if (fn == "lg" || fn == "log10") { if (a <= 0.0) return false; out = std::log10(a); return true; }
        if (fn == "log2") { if (a <= 0.0) return false; out = std::log2(a); return true; }
        if (fn == "log") {
            if (hasB) {
                if (a <= 0.0 || a == 1.0 || b <= 0.0) return false;
                out = std::log(b) / std::log(a);
                return true;
            }
            if (a <= 0.0) return false;
            out = std::log(a);
            return true;
        }
        if (fn == "exp") { out = std::exp(a); return true; }
        if (fn == "abs") { out = std::fabs(a); return true; }
        if (fn == "floor") { out = std::floor(a); return true; }
        if (fn == "ceil") { out = std::ceil(a); return true; }
        if (fn == "round") {
            if (hasB) {
                if (!std::isfinite(b)) return false;
                int dec = std::clamp(static_cast<int>(std::llround(b)), 0, 12);
                double p = std::pow(10.0, dec);
                out = std::round(a * p) / p;
                return true;
            }
            out = std::round(a);
            return true;
        }
        if (fn == "trunc") { out = std::trunc(a); return true; }
        if (fn == "sign") { out = (a > 0.0) ? 1.0 : ((a < 0.0) ? -1.0 : 0.0); return true; }
        if (fn == "deg") { out = a * 180.0 / kPi; return true; }
        if (fn == "rad") { out = a * kPi / 180.0; return true; }
        if (fn == "fact") { out = calcFact(a); return true; }
        if (fn == "pow") { if (!hasB) return false; out = std::pow(a, b); return true; }
        if (fn == "min") {
            double m = args[0];
            for (size_t k = 1; k < args.size(); ++k) m = std::min(m, args[k]);
            out = m;
            return true;
        }
        if (fn == "max") {
            double m = args[0];
            for (size_t k = 1; k < args.size(); ++k) m = std::max(m, args[k]);
            out = m;
            return true;
        }
        if (fn == "gcd") { out = hasB ? calcGcd(a, b) : a; return true; }
        if (fn == "lcm") { out = hasB ? calcLcm(a, b) : a; return true; }
        if (fn == "ncr" || fn == "comb") { if (!hasB) return false; out = calcNcr(a, b); return true; }
        return false;
    }

    const std::vector<Token>& toks_;
    size_t pos_ = 0;
    int depth_ = 0;
};

std::string formatNumber(double v) {
    if (std::fabs(v) < 1e-12) v = 0.0;
    double rounded = std::round(v);
    if (std::fabs(v - rounded) < 1e-10 && std::fabs(rounded) < 1e15) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.0f", rounded);
        return buf;
    }
    std::ostringstream oss;
    oss << std::setprecision(10) << v;
    std::string s = oss.str();
    if (s.find('.') != std::string::npos && s.find('e') == std::string::npos && s.find('E') == std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s;
}

} // namespace

CalcResult Calculator::evaluate(const std::string& input) {
    CalcResult res;
    std::string s = input;
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    if (s.empty()) return res;

    bool explicitEq = (!s.empty() && s.front() == '=');
    if (explicitEq) {
        s.erase(s.begin());
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    }
    if (!s.empty() && s.back() == '=') {
        s.pop_back();
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    }
    if (s.empty()) return res;

    std::vector<Token> toks;
    if (!tokenize(s, toks)) return res;

    bool hasOpOrFn = explicitEq;
    if (!hasOpOrFn) {
        for (const auto& t : toks) {
            if (t.kind == TokKind::Plus || t.kind == TokKind::Minus || t.kind == TokKind::Star ||
                t.kind == TokKind::Slash || t.kind == TokKind::Percent || t.kind == TokKind::Caret ||
                t.kind == TokKind::Bang || t.kind == TokKind::LParen || t.kind == TokKind::Deg ||
                t.isFunc || t.isRadixLit || (t.isConst && t.text != "e")) {
                hasOpOrFn = true;
                break;
            }
        }
    }
    if (!hasOpOrFn) return res;

    Parser p(toks);
    double val = 0.0;
    if (!p.parse(val)) return res;

    res.valid = true;
    res.expr = s;
    res.value = val;
    res.formatted = formatNumber(val);
    if (val >= 0.0 && val <= 4294967295.0 && std::floor(val) == val && val >= 16.0) {
        char hbuf[32];
        std::snprintf(hbuf, sizeof(hbuf), "0x%llX", static_cast<unsigned long long>(val));
        res.extra = hbuf;
    }
    return res;
}

void Calculator::copyToClipboard(const std::string& text) {
    if (text.empty()) return;
    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        execlp("wl-copy", "wl-copy", "--", text.c_str(), nullptr);
        _exit(127);
    }
}

bool Calculator::runSelfTest() {
    struct Case { const char* expr; const char* expected; };
    const Case cases[] = {
        {"2+2", "4"},
        {"2^10", "1024"},
        {"5!", "120"},
        {"sqrt(144)", "12"},
        {"sqrt 16", "4"},
        {"sin(30°)", "0.5"},
        {"sin 30°", "0.5"},
        {"sin(30°", "0.5"},
        {"cos(60°)", "0.5"},
        {"tan(45°)", "1"},
        {"tg(45°)", "1"},
        {"cot(45°)", "1"},
        {"ctg(45°)", "1"},
        {"sin(45 deg)*sqrt(2)", "1"},
        {"2sin(30°)", "1"},
        {"sin(pi)", "0"},
        {"cos(0)", "1"},
        {"sinh(0)", "0"},
        {"cosh(0)", "1"},
        {"=tan(0)", "0"},
        {"1,5+2,5", "4"},
        {"log2(1024)", "10"},
        {"log(2, 1024)", "10"},
        {"ln(e^3)", "3"},
        {"0xFF", "255"},
        {"0b1010", "10"},
    };
    for (const auto& c : cases) {
        auto r = evaluate(c.expr);
        if (!r.valid || r.formatted != c.expected) {
            std::fprintf(stderr, "Calculator self-test FAILED: '%s' -> valid=%d got='%s' expected='%s'\n",
                         c.expr, r.valid ? 1 : 0, r.formatted.c_str(), c.expected);
            return false;
        }
    }
    if (evaluate("firefox").valid || evaluate("e").valid || evaluate("tan(90°)").valid || evaluate("cot(0)").valid) {
        std::fprintf(stderr, "Calculator self-test FAILED: invalid expression evaluated as math\n");
        return false;
    }
    return true;
}

} // namespace dn
