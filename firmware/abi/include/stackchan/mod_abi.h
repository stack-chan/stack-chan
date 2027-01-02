#pragma once
#include "artwork_abi.h"
#include "camera_abi.h"
#include "face_button_abi.h"
#include "http_auth_abi.h"
#include "input_abi.h"
#include <stdint.h>

// ABI v1 uses wasm32 little-endian integers and IEEE binary32. Strings are
// length-delimited UTF-8. The call borrows its buffer until it returns.
enum sc_operation {
    SC_HTTP_SECONDARY_OPEN = 440,
    SC_HTTP_SECONDARY_READ,
    SC_HTTP_SECONDARY_CLOSE,
    SC_MINI_APP_OPEN_WIDGETS,
    SC_HTTP_REDIRECT_TARGET,
    SC_HTTP_SECONDARY_REDIRECT_TARGET,
    SC_DNS_CLAIM = 200,
    SC_DNS_ADVERTISE,
    SC_DNS_UPDATE,
    SC_DNS_DISCOVER,
    SC_DNS_NEXT,
    SC_DNS_CLOSE,
    SC_MOTION_SENSE,
    SC_MOTION_LOOK_AT = 181,
    SC_MOTION_LOOK_AWAY,
    SC_RS30X_PAN_PRESENT = 184,
    SC_RS30X_PAN_TIMED_ANGLE,
    SC_INPUT_CAPS = 120,
    SC_INPUT_LISTEN,
    SC_INPUT_RUN,
    SC_INPUT_PANEL_SAMPLE,
    SC_INPUT_CONFIGURE_PANEL,
    SC_INPUT_NEXT,
    SC_INPUT_TEST_COUNTS,
    SC_INPUT_TEST_CAPTURE,
    SC_INPUT_TEST_DELIVERED,
    SC_LIGHT_BLINK = 140,
    SC_LIGHT_RAINBOW,
    SC_LIGHT_PRESENT,
    SC_BATTERY_LEVEL,
    SC_LIGHT_TRACE,
    SC_MAIN_OPEN = 150,
    SC_MAIN_CLOSE,
    SC_MAIN_SHOW_FACE,
    SC_MAIN_CURRENT,
    SC_MAIN_TEXT,
    SC_MAIN_CANVAS,
    SC_MAIN_SPRITE,
    SC_MAIN_QR,
    SC_MAIN_SCENE3D,
    SC_MOTION_GET_POSE = 180,
    SC_USB_DOCK_START = 166,
    SC_USB_DOCK_POLL,
    SC_USB_DOCK_CLOSE,
    SC_BALLOON_SHOW = 0x100,
    SC_BALLOON_HIDE,
    SC_HAND = 1,
    SC_PROP,
    SC_EFFECT,
    SC_EMOTION,
    SC_EYE,
    SC_MOUTH,
    SC_COLOR,
    SC_NETWORK,
    SC_RENDERED_FRAMES,
    SC_SAY,
    SC_AUDIO_ACQUIRE,
    SC_AUDIO_INPUT,
    SC_AUDIO_VOLUME,
    SC_AUDIO_READ,
    SC_AUDIO_WRITE,
    SC_AUDIO_RELEASE,
    SC_TORQUE,
    SC_POSE,
    SC_LIGHT_ON,
    SC_LIGHT_OFF,
    SC_HTTP_OPEN,
    SC_HTTP_READ,
    SC_HTTP_CLOSE,
    SC_REQUEST_CLOSE,
    SC_NETWORK_WAIT,
    SC_CRC32,
    SC_DRAWER_SET,
    SC_DRAWER_ADD,
    SC_DRAWER_REMOVE,
    SC_DRAWER_OPEN,
    SC_DRAWER_CLOSE,
    SC_SCHEDULE,
    SC_FRAME_WINDOW,
    SC_AUDIO_STATS,
    SC_VOICE_TIMING,
    SC_MINI_APP_REGISTER,
    SC_MINI_APP_UNREGISTER,
    SC_MINI_APP_SET_VIEW,
    SC_MINI_APP_LAUNCHER,
    SC_MINI_APP_CLOSE,
    SC_MINI_APP_SPRITE,
    SC_MINI_APP_CANVAS,
    SC_MINI_APP_SCHEDULE_FRAME,
    SC_AVDS_REGISTER = 108,
    SC_AVATAR_UNREGISTER,
    SC_IMAGE_AVATAR_REGISTER,
    SC_FACE_MOTION_INTERVAL,
    SC_FACE_MOTION_READ,
    SC_FACE_MOTION_APPLY,
    SC_FACE_DESIGN = 64,
    SC_FACE_GAZE,
    SC_FACE_MOTION,
    SC_AUDIO_ABORT = 374,
    SC_AUDIO_PREPARE = 78,
    SC_AUDIO_DRAIN = 79,
    SC_CAMERA_AVAILABLE = 80,
    SC_CAMERA_START,
    SC_CAMERA_CAPTURE,
    SC_CAMERA_READ,
    SC_CAMERA_RELEASE_FRAME,
    SC_CAMERA_STOP,
    SC_CAMERA_TEST_PATTERN
};
enum sc_status {
    SC_OK = 0, SC_INVALID = -1, SC_UNAVAILABLE = -2, SC_BUSY = -3,
    SC_IO = -4, SC_LIMIT = -5
};
enum sc_event { SC_LAUNCH = 0, SC_TOUCH_ENDED = 1, SC_CLOSE = 2, SC_CONTEXT_CREATED = 3, SC_TIMER = 4, SC_FACE_MOTION_TICK = 5, SC_INPUT_CHANGED = 6 };
struct sc_eye { uint32_t eye; float open; };
struct sc_face_motion_pose {
    float left_open, right_open, mouth, breath, left_x, left_y, right_x, right_y;
    uint32_t emotion;
    uint16_t primary, secondary;
};
struct sc_face_motion_tick { uint32_t interval_ms; struct sc_face_motion_pose pose; };
struct sc_gaze { uint32_t eye; float x, y; };
struct sc_color { uint8_t theme, r, g, b; };
#define SC_AUDIO_MAX_BUFFER_BYTES (128u * 1024u)
struct sc_budget { uint32_t milliseconds, bytes; };
// SC_AUDIO_READ / WRITE append mono int16_t samples after this header.
struct sc_pcm { uint32_t sample_rate; };
struct sc_audio_stats {
    uint32_t submitted_frames, output_frames, output_sample_rate, underruns;
    uint32_t longest_gap_us, output_level_q15, peak_level_q15;
};
struct sc_voice_timing {
    uint64_t now_us, last_input_us, first_output_us;
    uint64_t reply_first_frame_us, reply_last_frame_us, reply_max_frame_gap_us;
    uint32_t reply_frames, reserved;
};
struct sc_point { float x, y, z; };
// SC_MAIN_SCENE3D: main session, header, then count triangles. RGB565.
enum { SC_SCENE3D_MAX_TRIANGLES = 128 };
struct sc_scene3d {
    uint16_t handle, count, background, reserved;
    struct sc_point eye, target;
    float fov_degrees;
};
struct sc_scene3d_triangle {
    struct sc_point a, b, c;
    uint16_t color, reserved;
};
struct sc_pose { float yaw, pitch, roll, seconds; };
struct sc_light { uint8_t r, g, b, reserved; uint32_t duration_ms; int32_t index, count; };
// URL, content type, Authorization header value, then request body follow the header.
// method: 0 GET, 1 POST, 2 DELETE. On success status contains the HTTP response code.
#define SC_HTTP_DEADLINE_45S 0x100u
struct sc_http_open {
    uint32_t method, url_size, content_type_size, authorization_size, body_size;
    int32_t status;
};
// SC_HTTP_READ fills the bytes following this header, then sets count. Zero is EOF.
struct sc_http_read { uint32_t count; };
enum { SC_DRAWER_ACTION_BASE = 0x10000 };
enum { SC_MINI_APP_CREATE_BASE = 0x20000, SC_MINI_APP_DISPOSE_BASE = 0x30000,
       SC_MINI_APP_TOUCH_BASE = 0x40000, SC_MINI_APP_FRAME_BASE = 0x60000,
       SC_MINI_APP_TOUCH_BEGIN_BASE = 0x70000 };
enum { SC_MAIN_CHANGED = 0x1000000, SC_MAIN_TOUCH_BASE = 0x1100000 };
enum {
    SC_MINI_ICON_DEFAULT,
    SC_MINI_ICON_PLAY,
    SC_MINI_ICON_APPS,
    SC_MINI_ICON_BACK,
    SC_MINI_ICON_CAMERA,
    SC_MINI_ICON_CHECK,
    SC_MINI_ICON_CLOSE,
    SC_MINI_ICON_CLOCK,
    SC_MINI_ICON_LANGUAGE,
    SC_MINI_ICON_MENU,
    SC_MINI_ICON_MICROPHONE,
    SC_MINI_ICON_OFFLINE,
    SC_MINI_ICON_PALETTE,
    SC_MINI_ICON_RETRY,
    SC_MINI_ICON_SCAN,
    SC_MINI_ICON_SETTINGS,
    SC_MINI_ICON_VOLUME,
    SC_MINI_ICON_WIFI,
    SC_MINI_ICON_COUNT
};
struct sc_mini_app { uint32_t handle; char id[65], title[129]; uint8_t icon, reserved; };
struct sc_mini_app_view { uint32_t handle; char text[257]; uint8_t reserved[3]; };
enum { SC_MINI_RECT = 0, SC_MINI_SPRITE = 1, SC_MINI_GLYPH = 2 };
struct sc_mini_canvas { uint16_t handle, count, background, reserved; };
// sprite is the opacity for rectangles and the atlas slot for sprite blits.
struct sc_mini_draw { uint8_t kind, sprite; int16_t x, y; uint16_t width, height, color; };
// SC_MAIN_QR borrows a main session ID followed by 1..320 complete UTF-8 bytes.
enum { SC_QR_MAX_BYTES = 320 };
struct sc_mini_sprite { uint16_t handle; uint8_t slot, reserved; uint16_t width, height, transparent; };
struct sc_mini_frame_timer { uint32_t handle, delay_ms; };
struct sc_drawer_button { uint32_t action_id; char key[32], label[64], icon[16]; };

// command 1 starts a new window; command 0 ends it. Offsets use the device
// monotonic clock, relative to the window start. Only completed frames count.
struct sc_frame_window {
    uint32_t command, frames;
    uint64_t elapsed_us, first_us, last_us, max_gap_us;
};
