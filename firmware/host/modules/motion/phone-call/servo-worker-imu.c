#include "xsmc.h"
#include "driver/i2c_master.h"
#include <math.h>

enum {
  kBMI270Address = 0x69,
  kChipIdRegister = 0x00,
  kBMI270ChipId = 0x24,
  kAccelerometerData = 0x0C,
  kGyroRange = 0x43,
  kPowerControl = 0x7D,
  kAccelerometerAndGyro = 0x06,
  kReadTimeoutMs = 15,
};

static bool readRegister(i2c_master_dev_handle_t device, uint8_t reg, uint8_t *output, size_t size)
{
  return ESP_OK == i2c_master_transmit_receive(device, &reg, 1, output, size, kReadTimeoutMs);
}

static double axis(const uint8_t *bytes)
{
  return (int16_t)((uint16_t)bytes[1] << 8 | bytes[0]);
}

void xs_phone_read_yaw_imu_speed(xsMachine *the)
{
  const i2c_device_config_t config = {
    .dev_addr_length = I2C_ADDR_BIT_LEN_7,
    .device_address = kBMI270Address,
    .scl_speed_hz = 400000,
  };
  static const double gyroFullScale[] = {2000, 1000, 500, 250, 125};

  // The board provider owns BMI270 initialization. Borrow its I2C controller for one read.
  for (int port = 0; port < I2C_NUM_MAX; port++) {
    i2c_master_bus_handle_t bus;
    i2c_master_dev_handle_t device;
    if (ESP_OK != i2c_master_get_bus_handle(port, &bus) ||
        ESP_OK != i2c_master_bus_add_device(bus, &config, &device))
      continue;

    uint8_t id, power, range, data[12];
    bool found = readRegister(device, kChipIdRegister, &id, 1) && id == kBMI270ChipId;
    bool valid = found &&
      readRegister(device, kPowerControl, &power, 1) && (power & kAccelerometerAndGyro) == kAccelerometerAndGyro &&
      readRegister(device, kGyroRange, &range, 1) && (range & 7) < sizeof(gyroFullScale) / sizeof(gyroFullScale[0]) &&
      readRegister(device, kAccelerometerData, data, sizeof(data));
    i2c_master_bus_rm_device(device);
    if (!found)
      continue;
    if (!valid)
      return;

    double ax = axis(data), ay = axis(data + 2), az = axis(data + 4);
    double length = sqrt(ax * ax + ay * ay + az * az);
    if (length > 0) {
      double projected = ax * axis(data + 6) + ay * axis(data + 8) + az * axis(data + 10);
      xsmcSetNumber(xsResult, projected / length * gyroFullScale[range & 7] / 32768.0);
    }
    return;
  }
}
