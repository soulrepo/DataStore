#include "blob.h"

#include <algorithm>
#include <cmath>

namespace ds {

static const double TENS[PLACES + 1] = {1, 10, 100, 1000, 10000};

Keys::Keys(std::vector<double> numbers) {
    for (double n : numbers)
        if (!std::isnan(n)) all.push_back(n + 0.0);  // no -0, which equals 0
    std::sort(all.begin(), all.end());
    all.erase(std::unique(all.begin(), all.end()), all.end());
    int32_t i;
    for (double n : all)
        if (whole(n, i)) small.push_back(zigzag(i));
    std::sort(small.begin(), small.end());
}

size_t Blob::bytes() const {
    size_t n = data.capacity();
    for (const std::string &s : strings) n += s.size() + sizeof(std::string);
    return n;
}

int64_t Blob::string(std::string_view s) const {
    for (size_t i = 0; i < strings.size(); i++)
        if (strings[i] == s) return int64_t(i);
    return -1;
}

bool Blob::is_string(size_t at, std::string_view s) const {
    if (data[at] != STRING) return false;
    at++;
    return strings[varint(at)] == s;
}

uint32_t Blob::varint(size_t &at) const {
    uint32_t v = 0;
    for (int shift = 0;; shift += 7) {
        uint8_t b = data[at++];
        v |= uint32_t(b & 0x7f) << shift;
        if (!(b & 0x80)) return v;
    }
}

Scalar Blob::scalar(size_t &at) const {
    uint8_t tag = data[at++];
    switch (tag) {
    case FALSE_:
    case TRUE_:
        return {Scalar::BOOL, double(tag == TRUE_), 0};
    case DOUBLE: {
        double n;
        std::memcpy(&n, &data[at], 8);
        at += 8;
        return {Scalar::NUM, n, 0};
    }
    case STRING:
        return {Scalar::STR, 0, varint(at)};
    default: {
        uint32_t z = varint(at);
        int32_t m = int32_t(z >> 1) ^ -int32_t(z & 1);
        return {Scalar::NUM, double(m) / TENS[tag - DECIMAL], 0};
    }
    }
}

void Blob::skip(size_t &at) const {
    uint8_t tag = data[at++];
    if (tag <= TRUE_) return;
    if (tag == DOUBLE) {
        at += 8;
    } else if (tag == TABLE) {
        uint32_t nh = varint(at), na = varint(at);
        for (uint64_t n = uint64_t(nh) * 2 + na; n > 0; n--) skip(at);
    } else {
        varint(at);
    }
}

bool Blob::has(size_t at, uint32_t field, const Keys &keys) const {
    if (data[at] != TABLE) return false;
    at++;
    uint32_t pairs = varint(at);
    varint(at);
    bool found = false;
    for (; pairs > 0; pairs--) {
        bool ours = false;
        if (data[at] == STRING) ours = scalar(at).str == field;
        else skip(at);
        if (!ours || data[at] != TABLE) {
            skip(at);
            // A later entry of one name replaces the earlier.
            if (ours) found = false;
            continue;
        }
        at++;
        uint32_t nh = varint(at), na = varint(at);
        found = false;
        for (double k : keys.all) found |= k >= 1 && k <= na && k == std::floor(k);
        for (; nh > 0; nh--) {
            if (data[at] == DECIMAL) {
                at++;
                found |= std::binary_search(keys.small.begin(), keys.small.end(), varint(at));
            } else {
                Scalar s = scalar(at);
                found |= s.kind == Scalar::NUM && std::binary_search(keys.all.begin(), keys.all.end(), s.num);
            }
            skip(at);
        }
        for (; na > 0; na--) skip(at);
    }
    return found;
}

void put_varint(Bytes &out, uint32_t v) {
    for (; v >= 0x80; v >>= 7) out.push_back(uint8_t(v) | 0x80);
    out.push_back(uint8_t(v));
}

void put_decimal(Bytes &out, int32_t m, int places) {
    out.push_back(uint8_t(DECIMAL + places));
    put_varint(out, zigzag(m));
}

void put_scalar(Bytes &out, const Scalar &s) {
    if (s.kind == Scalar::BOOL) {
        out.push_back(s.num != 0 ? TRUE_ : FALSE_);
    } else if (s.kind == Scalar::STR) {
        out.push_back(STRING);
        put_varint(out, s.str);
    } else {
        out.push_back(DOUBLE);
        const auto *b = reinterpret_cast<const uint8_t *>(&s.num);
        out.insert(out.end(), b, b + 8);
    }
}

void put_table(Bytes &out, uint32_t nh, const Bytes &keyed, uint32_t na, const Bytes &listed) {
    out.push_back(TABLE);
    put_varint(out, nh);
    put_varint(out, na);
    out.insert(out.end(), keyed.begin(), keyed.end());
    out.insert(out.end(), listed.begin(), listed.end());
}

}  // namespace ds
