// DataStore.dll: benilla-octo's data store in the 1.12.1 client (build 5875). Loaded by VanillaFixes
// from dlls.txt, which calls `Load` on the main thread before the interface starts.
//
// One hook reads a listed data file where the client would have run it (0x704AE0, which compiles and
// runs a buffer), and one lets Lua call this DLL's functions (0x42A320, which ends the game over a
// function outside WoW.exe).
#include <windows.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

#include "store.h"

namespace {


constexpr uintptr_t RUN_BUFFER = 0x704AE0;
constexpr uintptr_t CHECK_FUNCTION = 0x42A320;
constexpr uintptr_t GET_CONTEXT = 0x7040D0;
constexpr uintptr_t ADDON_METADATA = 0x51E220;
constexpr uintptr_t STRTOD = 0x741E39;

// The .toc line an addon lists its data files in.
constexpr char DIRECTIVE[] = "X-DataStore";

char log_path[MAX_PATH];
HMODULE self;
uintptr_t self_end;

void say(const char *format, ...) {
    FILE *f = std::fopen(log_path, "a");
    if (!f) return;
    va_list args;
    va_start(args, format);
    std::vfprintf(f, format, args);
    va_end(args);
    std::fputc('\n', f);
    std::fclose(f);
}

// Send `target` to `handler`. Returns what to call for the function as it was, null when its code is
// not `expected`. Another DLL's hook, a jump there already, is called next.
void *hook(uintptr_t target, const uint8_t *expected, size_t size, void *handler) {
    auto *code = reinterpret_cast<uint8_t *>(target);
    auto jump = [](uint8_t *at, uintptr_t to) {
        int32_t distance = int32_t(to - reinterpret_cast<uintptr_t>(at) - 5);
        at[0] = 0xE9;
        std::memcpy(at + 1, &distance, 4);
    };
    void *original;
    if (code[0] == 0xE9) {
        int32_t distance;
        std::memcpy(&distance, code + 1, 4);
        original = code + 5 + distance;
        size = 5;
    } else if (std::memcmp(code, expected, size) == 0) {
        auto *moved = static_cast<uint8_t *>(VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!moved) return nullptr;
        std::memcpy(moved, code, size);
        jump(moved + size, target + size);
        DWORD was;
        if (!VirtualProtect(moved, 32, PAGE_EXECUTE_READ, &was)) return nullptr;
        original = moved;
    } else {
        return nullptr;
    }
    DWORD was;
    if (!VirtualProtect(code, size, PAGE_EXECUTE_READWRITE, &was)) return nullptr;
    jump(code, reinterpret_cast<uintptr_t>(handler));
    std::memset(code + 5, 0x90, size - 5);
    VirtualProtect(code, size, was, &was);
    FlushInstructionCache(GetCurrentProcess(), code, size);
    return original;
}

using CheckFunction = void(LUAFN *)(uintptr_t);
CheckFunction check_function;

void LUAFN on_check_function(uintptr_t f) {
    if (f >= reinterpret_cast<uintptr_t>(self) && f < self_end) return;
    check_function(f);
}

// `path` with `/` as `\` and each `folder\..\` taken out.
std::string plain_path(std::string path) {
    for (char &c : path)
        if (c == '/') c = '\\';
    for (size_t up; (up = path.find("\\..\\")) != std::string::npos && up > 0;) {
        size_t folder = path.rfind('\\', up - 1);
        folder = folder == std::string::npos ? 0 : folder + 1;
        path.erase(folder, up + 4 - folder);
    }
    return path;
}

// Whether the chunk `name` is a data file its own addon lists.
bool is_listed(const char *name) {
    static const std::string ROOT = "@Interface\\AddOns\\";
    if (_strnicmp(name, "@Interface", 10) != 0) return false;
    std::string path = plain_path(name);
    if (_strnicmp(path.c_str(), ROOT.c_str(), ROOT.size()) != 0) return false;
    size_t slash = path.find('\\', ROOT.size());
    if (slash == std::string::npos) return false;
    std::string addon = path.substr(ROOT.size(), slash - ROOT.size()), file = path.substr(slash + 1);
    const char *list = reinterpret_cast<const char *(LUAFN *)(const char *, const char *)>(ADDON_METADATA)(addon.c_str(), DIRECTIVE);
    if (!list) return false;
    std::string files = list;
    for (size_t from = 0; from <= files.size();) {
        size_t comma = std::min(files.find(',', from), files.size());
        size_t a = files.find_first_not_of(" \t", from), b = files.find_last_not_of(" \t\r", comma ? comma - 1 : 0);
        if (a < comma && b != std::string::npos && b >= a &&
            _stricmp(plain_path(files.substr(a, b + 1 - a)).c_str(), file.c_str()) == 0)
            return true;
        from = comma + 1;
    }
    return false;
}

// Take the file's data in place of running it. False leaves it to run.
bool take_file(const char *source, uint32_t size, const char *name) {
    auto *L = reinterpret_cast<lua::State *(*)()>(GET_CONTEXT)();
    if (!L || _strnicmp(name, "@Interface\\AddOns\\", 18) != 0) return false;
    if (!ds::install(L)) {
        static bool said;
        if (!said) say("DataStore could not be made");
        said = true;
        return false;
    }
    if (!is_listed(name)) return false;
    ds::File file;
    std::string why;
    if (!ds::parse(source, size, reinterpret_cast<ds::Strtod>(STRTOD), file, why)) {
        say("%s runs as a script: %s", name + 1, why.c_str());
        return false;
    }
    size_t records = file.records.size();
    if (!ds::assign(L, std::move(file))) {
        say("%s runs as a script: the variable it assigns is not in a table that is there", name + 1);
        return false;
    }
    say("%s: %u records, %u KB held in all", name + 1, unsigned(records), unsigned(ds::bytes() / 1024));
    return true;
}

using RunBuffer = int(LUAFN *)(const char *, uint32_t, const char *, void *);
RunBuffer run_buffer;

int LUAFN on_run_buffer(const char *source, uint32_t size, const char *name, void *errors) {
    try {
        if (source && name && take_file(source, size, name)) return 1;
    } catch (const std::exception &e) {
        say("%s runs as a script: %s", name, e.what());
    }
    return run_buffer(source, size, name, errors);
}

}  // namespace

extern "C" __declspec(dllexport) DWORD Load() {
    static LONG loaded;
    if (InterlockedCompareExchange(&loaded, 1, 0) != 0) return 0;
    std::remove(log_path);
    static const uint8_t CHECK_CODE[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x40};
    static const uint8_t RUN_CODE[] = {0x55, 0x8B, 0xEC, 0x53, 0x56};
    // Code that no DLL is known to hook, to tell the build by.
    static const uint8_t STRTOD_CODE[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x20, 0x56, 0x57, 0x8B, 0x7D, 0x08};
    static const uint8_t CHECKSTACK_CODE[] = {0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x08, 0x57, 0x8B, 0x7E, 0x0C};
    auto *exe = reinterpret_cast<uint8_t *>(GetModuleHandleA(nullptr));
    auto *nt = reinterpret_cast<IMAGE_NT_HEADERS *>(exe + reinterpret_cast<IMAGE_DOS_HEADER *>(exe)->e_lfanew);
    if (exe != reinterpret_cast<uint8_t *>(0x400000) || nt->OptionalHeader.SizeOfImage < 0x500000 ||
        std::memcmp(reinterpret_cast<void *>(STRTOD), STRTOD_CODE, sizeof STRTOD_CODE) != 0 ||
        std::memcmp(reinterpret_cast<void *>(0x6F2F30), CHECKSTACK_CODE, sizeof CHECKSTACK_CODE) != 0) {
        say("off: this is not the 1.12.1 client, build 5875");
        return 0;
    }
    check_function = reinterpret_cast<CheckFunction>(hook(CHECK_FUNCTION, CHECK_CODE, sizeof CHECK_CODE, reinterpret_cast<void *>(on_check_function)));
    if (check_function)
        run_buffer = reinterpret_cast<RunBuffer>(hook(RUN_BUFFER, RUN_CODE, sizeof RUN_CODE, reinterpret_cast<void *>(on_run_buffer)));
    say(run_buffer ? "DataStore 1 on" : "off: the client's code is not as expected");
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, void *) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        self = module;
        auto *base = reinterpret_cast<uint8_t *>(module);
        auto *nt = reinterpret_cast<IMAGE_NT_HEADERS *>(base + reinterpret_cast<IMAGE_DOS_HEADER *>(base)->e_lfanew);
        self_end = reinterpret_cast<uintptr_t>(base) + nt->OptionalHeader.SizeOfImage;
        GetModuleFileNameA(module, log_path, sizeof log_path);
        char *slash = std::strrchr(log_path, '\\');
        lstrcpynA(slash ? slash + 1 : log_path, "DataStore.log", 14);
    }
    return TRUE;
}
