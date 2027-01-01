#pragma once
#include <cstddef>
#include <cstdint>
struct mbedtls_md_info_t {};
#define MBEDTLS_MD_SHA256 1
const mbedtls_md_info_t* mbedtls_md_info_from_type(int);
int mbedtls_md(const mbedtls_md_info_t*, const uint8_t*, size_t, uint8_t*);
