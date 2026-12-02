#pragma once
#include "mod_abi.h"
#define SC_DNS_PENDING 0u
#define SC_DNS_READY 1u
#define SC_DNS_CONFLICT 2u
struct sc_dns_claim {
    char host[64];
    uint32_t state;
};
struct sc_dns_service {
    char host[64], name[64], type[64];
    uint16_t port, txt_size;
    uint8_t txt[256];
};
