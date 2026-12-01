#pragma once
#include "mod_abi.h"
#include <stdint.h>
#define SC_SERVER_OPEN 220u
#define SC_SERVER_NEXT 221u
#define SC_SERVER_REPLY 222u
#define SC_SERVER_CLOSE 223u
#define SC_SERVER_ADDRESS 224u
#define SC_SERVER_JSON_SELECT 225u
#define SC_SERVER_ROUTE_RESERVE 226u
#define SC_SERVER_BODY_LIMIT 16384u
#ifdef __cplusplus
enum sc_server_method : uint8_t {
#else
enum sc_server_method {
#endif
    SC_GET,
    SC_POST,
    SC_PUT,
    SC_PATCH,
    SC_DELETE
};
struct sc_server_options {
    uint32_t port, body_limit, handle;
};
struct sc_server_request {
    uint32_t handle, id, method, size;
    char uri[256], authorization[256];
};
struct sc_server_response {
    uint32_t handle, id, status, json, size;
};
struct sc_server_address {
    char text[24];
};

#ifdef __cplusplus
enum sc_json_selection : uint8_t {
#else
enum sc_json_selection {
#endif
    SC_JSON_ROOT,
    SC_JSON_FIELD,
    SC_JSON_ELEMENT
};
struct sc_json_selector {
    uint32_t mode, index, offset, length;
    char key[64];
};

struct sc_server_guard {
    uint32_t method, text_size;
    char path[128], text[96];
};
struct sc_guarded_server {
    struct sc_server_options base;
    struct sc_server_guard guard;
};
struct sc_server_reservation {
    uint32_t handle, active;
};
