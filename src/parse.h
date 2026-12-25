// A data file read without running it: one assignment, name["a"]["b"] = { [id] = record, ... },
// whose values are numbers, plain strings, booleans and tables of them. Anything else (a call, a
// name, an operator, an escape in a string) is refused, and the file runs as a script instead.
#pragma once
#include <string>
#include <utility>
#include <vector>

#include "blob.h"

namespace ds {

struct File {
    // The variable it assigns: a global's name and then the keys from there.
    std::vector<std::string> path;
    // Each record's id and place in `blob`, in id order.
    std::vector<std::pair<int32_t, uint32_t>> records;
    Blob blob;
};

// `strtod` is the one the Lua in use reads numerals with. False, and why, when refused.
using Strtod = double (*)(const char *, char **);
bool parse(const char *src, size_t size, Strtod strtod, File &out, std::string &why);

}  // namespace ds
