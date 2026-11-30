#pragma once
#include "mod_abi.h"
#include <stdint.h>
enum {
    SC_SERVER_OPEN = 220,
    SC_SERVER_NEXT,
    SC_SERVER_REPLY,
    SC_SERVER_CLOSE,
    SC_SERVER_ADDRESS,
    SC_SERVER_JSON_SELECT
};
enum sc_server_method { SC_GET, SC_POST, SC_PUT, SC_PATCH, SC_DELETE };
enum { SC_SERVER_BODY_LIMIT = 16384 };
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

enum sc_json_selection { SC_JSON_ROOT, SC_JSON_FIELD, SC_JSON_ELEMENT };
struct sc_json_selector {
    uint32_t mode, index, offset, length;
    char key[64];
};

enum { SC_SERVER_ROUTE_RESERVE = 226 };
struct sc_server_guard {
    uint32_t method, text_size;
    char path[128], text[96];
};
struct sc_guarded_server {
    sc_server_options base;
    sc_server_guard guard;
};
struct sc_server_reservation {
    uint32_t handle, active;
};
