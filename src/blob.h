// Records encoded in a few bytes each, to be built as Lua tables on request.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace ds {

enum Tag : uint8_t {
    FALSE_ = 0,
    TRUE_ = 1,
    DOUBLE = 2,
    STRING = 3,
    TABLE = 4,
    // DECIMAL + n: a whole number over 10^n, as a zigzag varint; n is at most PLACES.
    DECIMAL = 5,
};
constexpr int PLACES = 4;
// The deepest table a file may hold.
constexpr int MAX_DEPTH = 16;

inline uint32_t zigzag(int32_t m) { return (uint32_t(m) << 1) ^ uint32_t(m >> 31); }

// Whether `n` is a whole number an int32 holds.
inline bool whole(double n, int32_t &out) {
    if (!(n >= -2147483648.0 && n <= 2147483647.0)) return false;
    out = int32_t(n);
    return double(out) == n;
}

// The numbers Blob::has looks for.
struct Keys {
    std::vector<double> all;
    // Those a DECIMAL without places can hold, as it holds them.
    std::vector<uint32_t> small;
    explicit Keys(std::vector<double> numbers);
};

struct Scalar {
    enum { BOOL, NUM, STR } kind;
    double num;    // or the truth of a BOOL
    uint32_t str;  // an index into Blob::strings
};

// One data file's records, by the place each starts at.
struct Blob {
    std::vector<uint8_t> data;
    std::vector<std::string> strings;

    size_t bytes() const;
    // The index of the string `s`, or -1.
    int64_t string(std::string_view s) const;
    bool is_string(size_t at, std::string_view s) const;
    // Whether the record at `at` has a table under the string `field` that holds one of `keys`.
    bool has(size_t at, uint32_t field, const Keys &keys) const;

    uint32_t varint(size_t &at) const;
    Scalar scalar(size_t &at) const;
    void skip(size_t &at) const;
};

using Bytes = std::vector<uint8_t>;
void put_varint(Bytes &out, uint32_t v);
// m / 10^places, a decimal as the file writes it: at most nine digits, four of them places. Both are
// exact in a double, so their quotient is the number nearest the decimal.
void put_decimal(Bytes &out, int32_t m, int places);
void put_scalar(Bytes &out, const Scalar &s);
// A table of `keyed` pairs or of `listed` values, encoded already.
void put_table(Bytes &out, uint32_t nh, const Bytes &keyed, uint32_t na, const Bytes &listed);

}  // namespace ds
