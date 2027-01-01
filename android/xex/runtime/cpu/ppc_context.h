#pragma once
#include <cstdint>

// Vector registers hold their 16 bytes reversed: a word's lanes are in host order and its value in host byte order.
// Guest element i of n is host lane n - 1 - i.
typedef uint8_t XexVec __attribute__((vector_size(16)));

struct XexCr {
    bool lt;
    bool gt;
    bool eq;
    bool so;
};

struct XexContext;
using XexFunc = void(XexContext& __restrict ctx, uint8_t* base);

struct alignas(64) XexContext {
    uint64_t r[32];
    double f[32];
    XexVec v[128];
    XexCr cr[8];
    uint64_t ctr;
    uint64_t lr;
    uint8_t xer_ca;
    uint8_t xer_ov;
    uint8_t xer_so;
    uint32_t fpscr;
    uint32_t vscr_sat;
    uint64_t msr;
    // lwarx reservation
    uint32_t reserve_addr;
    uint64_t reserve_value;
    // runtime owned: the function of each code word (null if none) and the host side of each import
    XexFunc* const* table;
    XexFunc* const* imports;
    uint32_t thread_handle;
    void* host;
};

struct XexFuncMapping {
    uint32_t guest;
    XexFunc* host;  // the executable's override, else body
    XexFunc* body;
};

// an import the runtime binds to its host implementation, by library and ordinal
struct XexImport {
    const char* library;
    uint32_t ordinal;
};

// A place in a function an exception can go on at: after a __try block or a catch. resume is the function entered
// there, at the one ctr names.
struct XexResumePoint {
    uint32_t at;
    uint32_t function;
    XexFunc* body;
    XexFunc* resume;
};

// produced by the recompiler, exported by the game code DLL
extern "C" const XexFuncMapping XexFuncMappings[];
extern "C" const XexImport XexImports[];  // index order of ppc_imports, library null at the end
extern "C" const uint32_t XexCodeBase;
extern "C" const uint32_t XexCodeEnd;
extern "C" const uint32_t XexImageBase;
extern "C" const uint32_t XexImageEnd;
extern "C" const uint32_t XexEntryPoint;
extern "C" XexFunc* const XexBodies[];  // each recompiled body, in the order the executable's stubs index
extern "C" const uint8_t XexExactCallees[];  // per mapping: calls rely on the body, so it must not be overridden
extern "C" const XexResumePoint XexResumePoints[];  // in address order, at 0 at the end
extern "C" const uint32_t XexSymbols[];  // the addresses image_symbols.h names, as a title update moved them
extern "C" const char XexUpdate[];       // the SHA-1 of the title update package the code was built with, or ""
extern "C" const uint32_t XexLayout[];   // [xex] releases: the key count, then each XDK layout value by key
