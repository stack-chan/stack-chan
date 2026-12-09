#include "xsmc.h"
#include "mc.defines.h"
#include "esp_camera.h"
#include "freertos/FreeRTOS.h"

// The public esp_camera_fb_get() can block for seconds. Use the driver queue's one-tick wait for preview.
extern camera_fb_t *cam_take(TickType_t timeout);

void xs_phone_camera_open(xsMachine *the)
{
	if (esp_camera_sensor_get()) xsUnknownError("camera already open");
	const camera_config_t config = {
		.pin_pwdn = MODDEF_CAMERA_POWERDOWN,
		.pin_reset = MODDEF_CAMERA_RESET,
		.pin_xclk = MODDEF_CAMERA_XCLK,
		.pin_sccb_sda = MODDEF_CAMERA_SDA,
		.pin_sccb_scl = MODDEF_CAMERA_SCL,
		.sccb_i2c_port = MODDEF_CAMERA_I2C_PORT,
		.pin_d0 = MODDEF_CAMERA_D0,
		.pin_d1 = MODDEF_CAMERA_D1,
		.pin_d2 = MODDEF_CAMERA_D2,
		.pin_d3 = MODDEF_CAMERA_D3,
		.pin_d4 = MODDEF_CAMERA_D4,
		.pin_d5 = MODDEF_CAMERA_D5,
		.pin_d6 = MODDEF_CAMERA_D6,
		.pin_d7 = MODDEF_CAMERA_D7,
		.pin_vsync = MODDEF_CAMERA_VSYNC,
		.pin_href = MODDEF_CAMERA_HREF,
		.pin_pclk = MODDEF_CAMERA_PCLK,
		.xclk_freq_hz = MODDEF_CAMERA_XCLK_FREQ_HZ,
		.ledc_timer = LEDC_TIMER_0,
		.ledc_channel = LEDC_CHANNEL_0,
		.pixel_format = PIXFORMAT_RGB565,
		.frame_size = FRAMESIZE_96X96,
		.fb_count = 1,
		.fb_location = CAMERA_FB_IN_PSRAM,
		.grab_mode = CAMERA_GRAB_WHEN_EMPTY,
	};
	esp_err_t err = esp_camera_init(&config);
	if (err != ESP_OK) xsUnknownError("camera initialization failed (%d)", err);
}

void xs_phone_camera_close(xsMachine *the)
{
	esp_err_t err = esp_camera_deinit();
	if (err != ESP_OK) xsUnknownError("camera shutdown failed (%d)", err);
}

void xs_phone_camera_poll(xsMachine *the)
{
	const xsUnsignedValue size = 96 * 96 * 2;
	if (!esp_camera_sensor_get()) return;
	camera_fb_t *frame = cam_take(1);
	if (!frame) return;
	if (frame->len != size) {
		esp_camera_fb_return(frame);
		return;
	}
	xsTry {
		xsmcSetArrayBuffer(xsResult, frame->buf, size);
	} xsCatch {
		esp_camera_fb_return(frame);
		xsThrow(xsException);
	}
	esp_camera_fb_return(frame);
	uint8_t *bytes;
	xsUnsignedValue length;
	xsmcGetBufferWritable(xsResult, (void **)&bytes, &length);
	for (xsUnsignedValue i = 0; i < length; i += 2) {
		uint8_t high = bytes[i];
		bytes[i] = bytes[i + 1];
		bytes[i + 1] = high;
	}
}
