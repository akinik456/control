#include "program_identity.h"
#include <mbedtls/sha256.h>

namespace ProgramIdentity {

bool calculate(
    const uint8_t* data,
    size_t length,
    char* destination,
    size_t capacity)
{
    if (!data || !length ||
        !destination || capacity < kIdSize)
        return false;

    destination[0] = '\0';

    uint8_t hash[32];

    if (mbedtls_sha256_ret(
            data, length, hash, 0) != 0)
        return false;

    static constexpr char hex[] =
        "0123456789abcdef";

    for (size_t i = 0; i < sizeof(hash); ++i)
    {
        destination[i * 2] = hex[hash[i] >> 4];
        destination[i * 2 + 1] = hex[hash[i] & 0x0F];
    }

    destination[64] = '\0';

    return true;
}

}