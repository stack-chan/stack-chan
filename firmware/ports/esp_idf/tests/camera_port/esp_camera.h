#pragma once
#include <cstddef>
#include <cstdint>

enum pixformat_t : uint8_t { PIXFORMAT_RGB565, PIXFORMAT_GRAYSCALE };
enum framesize_t : uint8_t { FRAMESIZE_VGA, FRAMESIZE_QVGA };
enum : uint8_t { ESP_OK, LEDC_TIMER_0, LEDC_CHANNEL_0, CAMERA_FB_IN_PSRAM, CAMERA_GRAB_LATEST };

struct camera_config_t {
    int pin_pwdn, pin_reset, pin_xclk, pin_sccb_sda, pin_sccb_scl, sccb_i2c_port;
    int pin_d7, pin_d6, pin_d5, pin_d4, pin_d3, pin_d2, pin_d1, pin_d0;
    int pin_vsync, pin_href, pin_pclk, xclk_freq_hz, ledc_timer, ledc_channel;
    pixformat_t pixel_format;
    framesize_t frame_size;
    int fb_count, fb_location, grab_mode;
};
struct camera_fb_t {
    uint8_t* buf;
    size_t len, width, height;
    pixformat_t format;
};
struct sensor_t {
    int (*set_colorbar)(sensor_t*, int);
};
int esp_camera_init(const camera_config_t* config);
int esp_camera_deinit();
sensor_t* esp_camera_sensor_get();
camera_fb_t* esp_camera_fb_get();
void esp_camera_fb_return(camera_fb_t* frame);
