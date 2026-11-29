#pragma once

#include <stdint.h>
#include <stddef.h>

namespace ProgramIdentity {

constexpr size_t kIdSize = 65;

bool calculate(
    const uint8_t* data,
    size_t length,
    char* destination,
    size_t capacity);

}