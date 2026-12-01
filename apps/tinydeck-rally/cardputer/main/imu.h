#pragma once
namespace imu {
bool init();     // false: no sensor (tilt control stays off)
bool ok();
bool read(float *ax, float *ay, float *az);   // filtered, g
}
