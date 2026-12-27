#pragma once
#include "mbedtls/md.h"
#include "psa/crypto.h"
#include <cstdint>

namespace stackchan::peer {
inline bool sha256(const uint8_t* data, size_t length, uint8_t (&out)[32]) {
    const auto* md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    return md && mbedtls_md(md, data, length, out) == 0;
}

inline bool hmacSha256(const uint8_t (&key)[32], const uint8_t* data, size_t length, uint8_t (&out)[32]) {
    constexpr auto algorithm = PSA_ALG_HMAC(PSA_ALG_SHA_256);
    psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attributes, PSA_KEY_TYPE_HMAC);
    psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_SIGN_MESSAGE);
    psa_set_key_algorithm(&attributes, algorithm);
    psa_key_id_t id;
    if (psa_import_key(&attributes, key, sizeof(key), &id) != PSA_SUCCESS)
        return false;
    size_t written = 0;
    auto status = psa_mac_compute(id, algorithm, data, length, out, sizeof(out), &written);
    return psa_destroy_key(id) == PSA_SUCCESS && status == PSA_SUCCESS && written == sizeof(out);
}
} // namespace stackchan::peer
