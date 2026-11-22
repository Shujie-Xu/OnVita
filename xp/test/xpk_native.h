#pragma once
#include <cstdint>
#ifndef __cdecl
#define __cdecl
#endif

class iTVPStorageLister;
class XpkThiscallFixture {
public:
    virtual ~XpkThiscallFixture() = default;
    virtual uint32_t Pointer(iTVPStorageLister* value) = 0;
    virtual uint32_t Empty() = 0;
};
class XpkStackFixture {
public:
    virtual ~XpkStackFixture() = default;
    virtual uint32_t __cdecl Value() = 0;
};
