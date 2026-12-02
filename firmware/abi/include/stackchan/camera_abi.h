#pragma once
#include <stdint.h>

enum sc_camera_format { SC_RGB565_LE, SC_RGB565_BE, SC_CAMERA_JPEG, SC_CAMERA_YUV422 };
struct sc_camera_options { uint16_t width, height; uint32_t format; };
struct sc_camera_frame { struct sc_camera_options options; uint32_t token, length; };
struct sc_camera_read { uint32_t token, offset, length; };
