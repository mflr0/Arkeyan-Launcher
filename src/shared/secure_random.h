#pragma once

// Bytes from the system's cryptographic generator, for online secrets, nonces and keys. Shared word for word with the
// launcher (src/shared/secure_random.h). std::random_device is not used: the standard does not promise it is secure,
// and it throws on failure.
#include <cstdint>
#include <span>

namespace securerandom
{
    // Fills `out`; false when the system gives no bytes (then `out` must not be used). Never falls back to a weak source.
    [[nodiscard]] bool Fill(std::span<uint8_t> out);
}
