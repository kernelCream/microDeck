// Tilt steering needs a motion sensor, and this board has none built in. One plugged into the CN1
// I2C port (SDA IO9, SCL IO8) is found at boot: MPU-6050/6500/9250, QMI8658, LIS3DH/LIS2DH12 or
// ADXL345. The touch panel has the chip's only I2C controller, so CN1 is driven by software.
#pragma once

namespace tilt {
bool init();                              // looks for a sensor
bool ok();
const char *name();                       // the sensor found, or "none"
bool read(float *ax, float *ay, float *az);   // gravity in the sensor's axes (any unit)
}
