#pragma once
#include <stdint.h>
#include "driver/i2c_master.h"

namespace hw {
void init();
i2c_master_dev_handle_t i2c_dev(uint8_t addr);   // added to the shared bus on first use
bool g0_down();
constexpr float BATT_FULL_V = 4.15f;   // a just-charged cell with the Cardputer running: 100%
int battery_pct();             // -1 when it cannot be measured
float battery_volts();         // calibrated
float battery_raw_volts();     // as the ADC sees it
bool battery_charging();       // on USB: above a full cell's voltage
void battery_load_cal();       // after NVS is up
float battery_gain();          // 1.0: not calibrated
// Fully charged and just unplugged: this reading becomes BATT_FULL_V. 0 done, 1 still on USB,
// 2 not near full.
int battery_calibrate_full();
void battery_reset_cal();
uint32_t millis();
}
