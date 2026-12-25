#include "parse.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace ds {
namespace {

constexpr size_t MAX_BYTES = 64u << 20;

struct Refused {
    std::string why;
};

bool digit(int c) { return c >= '0' && c <= '9'; }
bool wordly(int c) { return digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

struct Parser {
    std::string_view src;
    Strtod strtod_;
    size_t at = 0;
    std::vector<std::string> strings;
    std::unordered_map<std::string_view, uint32_t> known;

    [[noreturn]] void refuse(const char *what) const {
        size_t line = 1 + std::count(src.begin(), src.begin() + std::min(at, src.size()), '\n');
        throw Refused{"line " + std::to_string(line) + ": " + what};
    }

    // The next byte, or -1 at the end.
    int peek() const { return at < src.size() ? uint8_t(src[at]) : -1; }

    // Past blanks and line comments.
    void blank() {
        for (;;) {
            int c = peek();
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                at++;
            } else if (c == '-' && src.substr(at, 2) == "--") {
                if (src.substr(at, 4) == "--[[") refuse("a block comment");
                while ((c = peek()) != -1 && c != '\n' && c != '\r') at++;
            } else {
                return;
            }
        }
    }

    void expect(char c) {
        blank();
        if (peek() != c) refuse((std::string("no `") + c + "`").c_str());
        at++;
    }

    // Past the table's `}`, if that is next.
    bool closes() {
        blank();
        bool ends = peek() == '}';
        at += ends;
        return ends;
    }

    // Past the `,` or `;` an entry needs unless it is the last.
    void separator() {
        blank();
        int c = peek();
        if (c == ',' || c == ';') at++;
        else if (c != '}') refuse("not a constant");
    }

    std::string_view word() {
        size_t from = at;
        while (wordly(peek())) at++;
        return src.substr(from, at - from);
    }

    std::string name() {
        blank();
        std::string_view w = word();
        if (w.empty() || digit(w[0])) refuse("no name");
        return std::string(w);
    }

    std::string_view string() {
        int quote = peek();
        if (quote != '"' && quote != '\'') refuse("no string");
        size_t from = ++at;
        for (;; at++) {
            int c = peek();
            if (c == quote) break;
            if (c == -1 || c == '\\' || c == '\n' || c == '\r' || c == 0) refuse("a string that is not plain");
        }
        at++;
        return src.substr(from, at - 1 - from);
    }

    // Past a decimal of at most nine digits, four of them places: its digits and its places. False,
    // and nothing passed, for any other number.
    bool decimal(int32_t &out, int &places) {
        size_t i = at;
        bool minus = i < src.size() && src[i] == '-';
        i += minus;
        int32_t m = 0;
        int digits = 0, point = -1;
        for (;; i++) {
            int c = i < src.size() ? uint8_t(src[i]) : -1;
            if (digit(c) && digits < 9) {
                m = m * 10 + (c - '0');
                digits++;
            } else if (c == '.' && point < 0) {
                point = digits;
            } else if (c == ' ' || c == ',' || c == ';' || c == '}' || c == ']' || c == '\t' || c == '\r' || c == '\n') {
                break;
            } else {
                return false;
            }
        }
        places = point < 0 ? 0 : digits - point;
        if (digits == 0 || places > PLACES || (minus && m == 0)) return false;
        at = i;
        out = minus ? -m : m;
        return true;
    }

    // A decimal numeral, read as the Lua in use reads it.
    double number() {
        bool minus = peek() == '-';
        at += minus;
        if (minus) blank();
        size_t from = at;
        bool some = false;
        int points = 0;
        for (; digit(peek()) || peek() == '.'; at++) {
            points += peek() == '.';
            some |= peek() != '.' && peek() != '0';
        }
        size_t digits = at - from - points;
        if (digits > 0 && (peek() == 'e' || peek() == 'E')) {
            at++;
            if (peek() == '+' || peek() == '-') at++;
            if (!digit(peek())) refuse("not a constant");
            while (digit(peek())) at++;
        }
        if (digits == 0 || points > 1 || wordly(peek())) refuse("not a constant");
        std::string text(src.substr(from, at - from));
        char *end = nullptr;
        double n = strtod_(text.c_str(), &end);
        if (end != text.c_str() + text.size()) refuse("not a constant");
        // Out of a double's range, or close to it.
        if (some ? !(n > 1e-300 && n < 1e300) : n != 0) refuse("not a constant");
        // 0 and -0 are one constant in Lua, the first the file has.
        if (minus && n == 0) refuse("a negative zero");
        return minus ? -n : n;
    }

    void put(Bytes &out) {
        int32_t m;
        int places;
        if (decimal(m, places)) return put_decimal(out, m, places);
        int c = peek();
        if (c == '"' || c == '\'') {
            std::string_view s = string();
            auto [it, fresh] = known.emplace(s, uint32_t(strings.size()));
            if (fresh) strings.emplace_back(s);
            put_scalar(out, {Scalar::STR, 0, it->second});
        } else if (c == 't' || c == 'f') {
            std::string_view w = word();
            if (w != "true" && w != "false") refuse("not a constant");
            put_scalar(out, {Scalar::BOOL, double(w == "true"), 0});
        } else {
            put_scalar(out, {Scalar::NUM, number(), 0});
        }
    }

    void value(Bytes &out, int depth) {
        blank();
        if (peek() != '{') return put(out);
        if (depth >= MAX_DEPTH) refuse("tables nested too deep");
        at++;
        uint32_t nh = 0, na = 0;
        Bytes keyed, listed;
        while (!closes()) {
            if (peek() == '[') {
                at++;
                blank();
                put(keyed);
                expect(']');
                expect('=');
                value(keyed, depth + 1);
                nh++;
            } else {
                value(listed, depth + 1);
                na++;
            }
            separator();
        }
        // A constructor stores listed values 32 at a time, between the keyed ones around them.
        if (nh > 0 && na > 0) refuse("keyed and listed values in one table");
        put_table(out, nh, keyed, na, listed);
    }

    void file(File &out) {
        // Every place in the data has to fit an uint32; the data is at most a few times the file.
        if (src.size() > MAX_BYTES) refuse("more than 64 MiB");
        out.path.push_back(name());
        for (;;) {
            blank();
            if (peek() == '[') {
                at++;
                blank();
                out.path.emplace_back(string());
                expect(']');
            } else if (peek() == '.') {
                at++;
                out.path.push_back(name());
            } else {
                break;
            }
        }
        expect('=');
        expect('{');
        while (!closes()) {
            expect('[');
            blank();
            int32_t id;
            int places;
            if (decimal(id, places) ? places != 0 : !whole(number(), id)) refuse("an id that is no whole number");
            expect(']');
            expect('=');
            out.records.emplace_back(id, uint32_t(out.blob.data.size()));
            value(out.blob.data, 0);
            separator();
        }
        blank();
        if (peek() == ';') {
            at++;
            blank();
        }
        if (at != src.size()) refuse("more than one assignment");
        // Of two records with one id the later stands, as in a constructor.
        auto &r = out.records;
        std::reverse(r.begin(), r.end());
        std::stable_sort(r.begin(), r.end(), [](auto &a, auto &b) { return a.first < b.first; });
        r.erase(std::unique(r.begin(), r.end(), [](auto &a, auto &b) { return a.first == b.first; }), r.end());
        out.blob.data.shrink_to_fit();
        out.blob.strings = std::move(strings);
        out.blob.strings.shrink_to_fit();
    }
};

}  // namespace

bool parse(const char *src, size_t size, Strtod strtod, File &out, std::string &why) {
    // The byte order mark, which luaL_loadbuffer skips too.
    if (size >= 3 && std::memcmp(src, "\xef\xbb\xbf", 3) == 0) {
        src += 3;
        size -= 3;
    }
    Parser p{std::string_view(src, size), strtod, 0, {}, {}};
    try {
        p.file(out);
        return true;
    } catch (const Refused &r) {
        why = r.why;
        return false;
    }
}

}  // namespace ds
