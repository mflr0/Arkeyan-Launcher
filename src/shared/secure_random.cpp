// The system's cryptographic generator (secure_random.h). Shared word for word with the launcher (src/shared/secure_random.cpp).
#include "secure_random.h"
#if defined(_WIN32)
#include <windows.h>
#include <bcrypt.h>
#elif defined(__APPLE__) || defined(__ANDROID__)
#include <stdlib.h>
#else
#include <cerrno>
#include <sys/random.h>
#endif

namespace securerandom
{
    bool Fill(std::span<uint8_t> out)
    {
#if defined(_WIN32)
        // One call per chunk: BCryptGenRandom takes a ULONG length.
        for (size_t done = 0; done < out.size();)
        {
            const size_t left = out.size() - done;
            const ULONG chunk = ULONG(left < (1u << 20) ? left : (1u << 20));
            if (!BCRYPT_SUCCESS(BCryptGenRandom(nullptr, out.data() + done, chunk, BCRYPT_USE_SYSTEM_PREFERRED_RNG)))
                return false;
            done += chunk;
        }
        return true;
#elif defined(__APPLE__) || defined(__ANDROID__)
        arc4random_buf(out.data(), out.size()); // the kernel's generator; it cannot fail
        return true;
#else
        for (size_t done = 0; done < out.size();)
        {
            const ssize_t got = getrandom(out.data() + done, out.size() - done, 0);
            if (got < 0)
            {
                if (errno == EINTR)
                    continue;
                return false;
            }
            done += size_t(got);
        }
        return true;
#endif
    }
}
