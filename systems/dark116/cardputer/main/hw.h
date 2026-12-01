#pragma once
#include <stdint.h>
#include "driver/i2c_master.h"

namespace hw {
void init();
i2c_master_dev_handle_t i2c_dev(uint8_t addr);
i2c_master_bus_handle_t i2c_bus();   // added to the shared bus on first use
bool g0_down();
int battery_pct();          // -1 when it cannot be measured
float battery_volts();
uint32_t millis();
}
