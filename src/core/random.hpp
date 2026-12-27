#pragma once

#include <cstdint>

#ifdef __SWITCH__
extern "C" {  // the header alone does not say so
#include <switch/kernel/random.h>
}
#else
#include <random>
#endif

namespace twns {

/// 64 random bits from the system. On the Switch std::random_device gives the same numbers
/// after every start of the program.
inline uint64_t randomBits() {
#ifdef __SWITCH__
    return randomGet64();
#else
    std::random_device device;
    return (uint64_t)device() << 32 | device();
#endif
}

}  // namespace twns
