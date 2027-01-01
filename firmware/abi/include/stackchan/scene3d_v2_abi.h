#pragma once
#include <stdint.h>

// Additive ABI; the existing triangle packet and child allowlist are unchanged.
enum sc_scene3d_v2_operation {
    SC_SCENE3D_CAPS = 640,
    SC_SCENE3D_ROLE_OPEN,
    SC_SCENE3D_ROLE_CLOSE,
    SC_SCENE3D_MESH_OPEN,
    SC_SCENE3D_MESH_WRITE,
    SC_SCENE3D_MESH_COMMIT,
    SC_SCENE3D_MESH_CLOSE,
    SC_MAIN_SCENE3D_V2,
    SC_MAIN_SCENE3D_POSE
};
enum sc_scene3d_role { SC_SCENE3D_FOREGROUND = 1, SC_SCENE3D_FACE = 2 };
enum {
    SC_SCENE3D_V2_INDEXED = 1,
    SC_SCENE3D_V2_DYNAMIC = 2,
    SC_SCENE3D_V2_RIGID = 4,
    SC_SCENE3D_V2_LAYERS = 8,
    SC_SCENE3D_V2_MAX_NODES = 8,
    SC_SCENE3D_V2_MAX_BANDS = 4,
    SC_SCENE3D_V2_MAX_DELAY_MS = 350,
    SC_SCENE3D_V2_MAX_VERTICES = 1024,
    SC_SCENE3D_V2_MAX_TRIANGLES = 1024,
    SC_SCENE3D_V2_MAX_CHUNK = 4096
};
struct sc_scene3d_caps {
    uint32_t role, schema, features, width, height, max_vertices, max_triangles, max_mesh_bytes, max_chunk;
};
struct sc_scene3d_scope {
    uint32_t role, main_session, token;
};
struct sc_scene3d_mesh_open {
    uint32_t role, token, revision, vertex_count, triangle_count;
};
struct sc_scene3d_mesh_ref {
    uint32_t role, token, revision;
};
// Sequential payload: vertices (IEEE binary32 XYZ), then indexed RGB565 triangles.
struct sc_scene3d_v2_vertex { float x, y, z; };
struct sc_scene3d_v2_triangle { uint16_t a, b, c, color; };
struct sc_scene3d_mesh_write {
    struct sc_scene3d_mesh_ref mesh;
    uint32_t offset;
};
struct sc_scene3d_v2_frame {
    struct sc_scene3d_mesh_ref mesh;
    uint16_t background, reserved;
    struct sc_scene3d_v2_vertex eye, target;
    float fov_degrees;
};
struct sc_scene3d_node {
    uint16_t parent, triangle_count; // 0 for root, otherwise one-based earlier node
    struct sc_scene3d_v2_vertex translation, velocity;
    float x, y, z, w; // local unit quaternion
    uint16_t tint, reserved;
};
struct sc_scene3d_pose {
    struct sc_scene3d_v2_frame frame;
    float ortho_half_height; // 0 selects perspective
    struct sc_scene3d_v2_vertex light_direction;
    uint16_t ambient, diffuse;
    uint16_t node_count, bands, delay_ms, reserved;
    struct sc_scene3d_node nodes[SC_SCENE3D_V2_MAX_NODES];
};

// Optional synchronous overlay pass after all temporal bands. Coordinates use
// a 480-unit square centred on the viewport. Never available to child modules.
enum { SC_MAIN_SCENE3D_COMPOSE=650, SC_LAYER_MAX=320 };
enum sc_layer_kind {
    SC_LAYER_QUAD=1, SC_LAYER_DISC, SC_LAYER_FLAT_DISC, SC_LAYER_ROD,
    SC_LAYER_MASK_BEGIN, SC_LAYER_MASK_END, SC_LAYER_LENS,
    SC_LAYER_TILE, SC_LAYER_ELLIPSOID, SC_LAYER_CAPSULE, SC_LAYER_END
};
struct sc_layer_command {
    uint32_t kind, rgb;
    float v[12];
};
struct sc_scene3d_composition {
    struct sc_scene3d_pose pose;
    struct sc_layer_command commands[SC_LAYER_MAX];
};
