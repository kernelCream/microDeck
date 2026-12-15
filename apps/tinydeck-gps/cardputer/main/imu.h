#pragma once
namespace imu {
bool init();   // false: no sensor (the compass then only knows the GPS course)
bool ok();
// accelerometer in g, gyro in degrees a second, both in the sensor's own (right-handed) axes
bool read(float a[3], float g[3]);
}
