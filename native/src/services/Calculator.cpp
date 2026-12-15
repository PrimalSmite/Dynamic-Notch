#include "Calculator.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace dn {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kE  = 2.71828182845904523536;

enum class TokKind {
    Num, Ident, Plus, Minus, Star, Slash, Percent, Caret, Bang, LParen, RParen, Deg, Comma, End
};

struct Token {
    TokKind kind = TokKind::End;
    double num = 0.0;
    std::string text;
};

bool tokenize(const std::string& s, std::vector<Token>& out) {
    out.clear();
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
            out.push_back({TokKind::Deg, 0.0, "°"});
            i += 2;
            continue;
        }
        // UTF-8 π (0xCF 0x80)
        if (c == 0xCF && i + 1 < n && static_cast<unsigned char>(s[i + 1]) == 0x80) {
            out.push_back({TokKind::Ident, 0.0, "pi"});
            i += 2;
            continue;
        }
        // UTF-8 × (0xC3 0x97) and ÷ (0xC3 0xB7) and − (0xE2 0x88 0x92)
        if (c == 0xC3 && i + 1 < n && static_cast<unsigned char>(s[i + 1]) == 0x97) {
            out.push_back({TokKind::Star, 0.0, "*"});
            i += 2;
            continue;
        }
        if (c == 0xC3 && i + 1 < n && static_cast<unsigned char>(s[i + 1]) == 0xB7) {
            out.push_back({TokKind::Slash, 0.0, "/"});
            i += 2;
            continue;
        }
        if (c == 0xE2 && i + 2 < n && static_cast<unsigned char>(s[i + 1]) == 0x88 &&
            static_cast<unsigned char>(s[i + 2]) == 0x92) {
            out.push_back({TokKind::Minus, 0.0, "-"});
            i += 3;
            continue;
        }

        if (std::isdigit(c) || c == '.') {
            size_t start = i;
            if (c == '0' && i + 1 < n && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
                i += 2;
                while (i < n && std::isxdigit(static_cast<unsigned char>(s[i]))) ++i;
                if (i == start + 2) return false;
                double v = static_cast<double>(std::strtoull(s.substr(start + 2, i - start - 2).c_str(), nullptr, 16));
                out.push_back({TokKind::Num, v, s.substr(start, i - start)});
                continue;
            }
            bool dot = false;
            while (i < n && (std::isdigit(static_cast<unsigned char>(s[i])) || s[i] == '.')) {
                if (s[i] == '.') {
                    if (dot) return false;
                    dot = true;
                }
                ++i;
            }
            if (i < n && (s[i] == 'e' || s[i] == 'E') && i + 1 < n &&
                (std::isdigit(static_cast<unsigned char>(s[i + 1])) || s[i + 1] == '+' || s[i + 1] == '-')) {
                ++i;
                if (i < n && (s[i] == '+' || s[i] == '-')) ++i;
                size_t expStart = i;
                while (i < n && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
                if (i == expStart) return false;
            }
            std::string numStr = s.substr(start, i - start);
            if (numStr == ".") return false;
            char* end = nullptr;
            double v = std::strtod(numStr.c_str(), &end);
            if (!end || end != numStr.c_str() + numStr.size()) return false;
            out.push_back({TokKind::Num, v, numStr});
            continue;
        }

        if (std::isalpha(c) || c == '_') {
            size_t start = i;
            while (i < n && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_')) ++i;
            std::string id = s.substr(start, i - start);
            std::transform(id.begin(), id.end(), id.begin(),
                           [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            out.push_back({TokKind::Ident, 0.0, id});
            continue;
        }

        switch (c) {
            case '+': out.push_back({TokKind::Plus, 0, "+"}); break;
            case '-': out.push_back({TokKind::Minus, 0, "-"}); break;
            case '*':
                if (i + 1 < n && s[i + 1] == '*') {
                    out.push_back({TokKind::Caret, 0, "^"});
                    ++i;
                } else {
                    out.push_back({TokKind::Star, 0, "*"});
                }
                break;
            case '/': out.push_back({TokKind::Slash, 0, "/"}); break;
            case '%': out.push_back({TokKind::Percent, 0, "%"}); break;
            case '^': out.push_back({TokKind::Caret, 0, "^"}); break;
            case '!': out.push_back({TokKind::Bang, 0, "!"}); break;
            case '(': out.push_back({TokKind::LParen, 0, "("}); break;
            case ')': out.push_back({TokKind::RParen, 0, ")"}); break;
            case ',': out.push_back({TokKind::Comma, 0, ","}); break;
            default: return false;
        }
        ++i;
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
    const Token& cur() const { return toks_[pos_]; }
    void adv() { if (pos_ + 1 < toks_.size()) ++pos_; }

    bool parseAdd(double& out) {
        if (!parseMul(out)) return false;
        while (cur().kind == TokKind::Plus || cur().kind == TokKind::Minus) {
            TokKind op = cur().kind;
            adv();
            double rhs = 0.0;
            if (!parseMul(rhs)) return false;
            out = (op == TokKind::Plus) ? (out + rhs) : (out - rhs);
        }
        return true;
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
            adv();
            if (!parseUnary(out)) return false;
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
                if (out < 0.0 || out > 170.0 || std::floor(out) != out) return false;
                double acc = 1.0;
                for (int k = 2; k <= static_cast<int>(out); ++k) acc *= k;
                out = acc;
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
            if (cur().kind != TokKind::RParen) return false;
            adv();
            return true;
        }
        if (cur().kind == TokKind::Ident) {
            std::string name = cur().text;
            adv();
            if (name == "pi") { out = kPi; return true; }
            if (name == "e") { out = kE; return true; }
            if (cur().kind != TokKind::LParen) return false;
            adv();
            double arg = 0.0;
            if (!parseAdd(arg)) return false;
            double arg2 = 0.0;
            bool hasArg2 = false;
            if (cur().kind == TokKind::Comma) {
                adv();
                if (!parseAdd(arg2)) return false;
                hasArg2 = true;
            }
            if (cur().kind != TokKind::RParen) return false;
            adv();

            if (!hasArg2) {
                if (name == "sin") { out = std::sin(arg); return true; }
                if (name == "cos") { out = std::cos(arg); return true; }
                if (name == "tan") { out = std::tan(arg); return true; }
                if (name == "asin") { out = std::asin(arg); return true; }
                if (name == "acos") { out = std::acos(arg); return true; }
                if (name == "atan") { out = std::atan(arg); return true; }
                if (name == "sqrt") { if (arg < 0) return false; out = std::sqrt(arg); return true; }
                if (name == "cbrt") { out = std::cbrt(arg); return true; }
                if (name == "abs") { out = std::fabs(arg); return true; }
                if (name == "ln") { if (arg <= 0) return false; out = std::log(arg); return true; }
                if (name == "log" || name == "log10") { if (arg <= 0) return false; out = std::log10(arg); return true; }
                if (name == "log2") { if (arg <= 0) return false; out = std::log2(arg); return true; }
                if (name == "exp") { out = std::exp(arg); return true; }
                if (name == "floor") { out = std::floor(arg); return true; }
                if (name == "ceil") { out = std::ceil(arg); return true; }
                if (name == "round") { out = std::round(arg); return true; }
                if (name == "deg") { out = arg * 180.0 / kPi; return true; }
                if (name == "rad") { out = arg * kPi / 180.0; return true; }
            } else {
                if (name == "pow") { out = std::pow(arg, arg2); return true; }
                if (name == "min") { out = std::min(arg, arg2); return true; }
                if (name == "max") { out = std::max(arg, arg2); return true; }
            }
            return false;
        }
        return false;
    }

    const std::vector<Token>& toks_;
    size_t pos_ = 0;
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

    // Require at least one operator, function paren, or hex prefix so plain numbers/words don't trigger calc card
    std::vector<Token> toks;
    if (!tokenize(s, toks)) return res;

    bool hasOpOrFn = false;
    for (const auto& t : toks) {
        if (t.kind == TokKind::Plus || t.kind == TokKind::Minus || t.kind == TokKind::Star ||
            t.kind == TokKind::Slash || t.kind == TokKind::Percent || t.kind == TokKind::Caret ||
            t.kind == TokKind::Bang || t.kind == TokKind::LParen || t.kind == TokKind::Deg) {
            hasOpOrFn = true;
            break;
        }
        if (t.kind == TokKind::Num && t.text.size() > 2 && t.text[0] == '0' &&
            (t.text[1] == 'x' || t.text[1] == 'X')) {
            hasOpOrFn = true;
            break;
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
        {"sin(30°)", "0.5"},
        {"log2(1024)", "10"},
        {"ln(e^3)", "3"},
        {"0xFF", "255"},
    };
    for (const auto& c : cases) {
        auto r = evaluate(c.expr);
        if (!r.valid || r.formatted != c.expected) {
            std::fprintf(stderr, "Calculator self-test FAILED: '%s' -> valid=%d got='%s' expected='%s'\n",
                         c.expr, r.valid ? 1 : 0, r.formatted.c_str(), c.expected);
            return false;
        }
    }
    // Plain word should not be valid
    if (evaluate("firefox").valid) {
        std::fprintf(stderr, "Calculator self-test FAILED: plain word 'firefox' evaluated as math\n");
        return false;
    }
    return true;
}

} // namespace dn
