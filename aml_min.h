// aml_min.h -- minimal AML (Android Mod Loader) interface used by GodMode64.
//
// RECONSTRUCTED from libGodMode64.so (v1.3). Only the vtable slots the mod
// really calls are named; every other slot is padding so the indices match:
//   slot  4 -> GetLib(soname)             (vtable offset 0x20)
//   slot  5 -> GetSym(handle, symbol)     (vtable offset 0x28)
//   slot  6 -> Hook(target, repl, &orig)  (vtable offset 0x30)
//   slot 28 -> GetLibHandle(soname)       (vtable offset 0xE0)
#pragma once
#include <stdint.h>

struct IAML {
    virtual void _unused0() {}
    virtual void _unused1() {}
    virtual void _unused2() {}
    virtual void _unused3() {}
    virtual uintptr_t GetLib(const char* soname) = 0;                    // slot 4  : base address of a loaded .so
    virtual void*     GetSym(void* libHandle, const char* symbol) = 0;   // slot 5  : dlsym-like lookup
    virtual bool      Hook(void* target, void* replacement, void** orig) = 0; // slot 6
    virtual void _unused7() {}
    virtual void _unused8() {}
    virtual void _unused9() {}
    virtual void _unused10() {}
    virtual void _unused11() {}
    virtual void _unused12() {}
    virtual void _unused13() {}
    virtual void _unused14() {}
    virtual void _unused15() {}
    virtual void _unused16() {}
    virtual void _unused17() {}
    virtual void _unused18() {}
    virtual void _unused19() {}
    virtual void _unused20() {}
    virtual void _unused21() {}
    virtual void _unused22() {}
    virtual void _unused23() {}
    virtual void _unused24() {}
    virtual void _unused25() {}
    virtual void _unused26() {}
    virtual void _unused27() {}
    virtual void*     GetLibHandle(const char* soname) = 0;              // slot 28 : dlopen-style handle
};

// Layout of the block returned by __GetModInfo(), dumped from .data of the .so.
struct ModInfoDesc {
    char           guid[48];      // +0x00  "net.godmode.aml"
    char           name[48];      // +0x30  "God Mode"
    char           version[16];   // +0x60  "1.3"
    char           author[48];    // +0x70  "Claude"
    void*          reserved;      // +0xA0  zero in the binary
    unsigned short numA;          // +0xA8  = 1  (meaning not recoverable from the binary)
    unsigned short numB;          // +0xAA  = 3  (meaning not recoverable from the binary)
    unsigned int   pad;           // +0xAC
};
static_assert(sizeof(ModInfoDesc) == 0xB0, "ModInfoDesc layout");
