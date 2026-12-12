#include <stdio.h>
#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
static void scan(int sda,int scl){
  i2c_master_bus_config_t c={.i2c_port=0,.sda_io_num=sda,.scl_io_num=scl,.clk_source=I2C_CLK_SRC_DEFAULT,.glitch_ignore_cnt=7,.flags.enable_internal_pullup=true};
  i2c_master_bus_handle_t h; if(i2c_new_master_bus(&c,&h)!=ESP_OK){printf("bus fail\n");return;}
  printf("SDA=%d SCL=%d:",sda,scl);
  for(int ad=0x08;ad<0x78;ad++) if(i2c_master_probe(h,ad,50)==ESP_OK) printf(" 0x%02x",ad);
  printf("\n"); i2c_del_master_bus(h);
}
void app_main(void){
  esp_log_level_set("*", ESP_LOG_NONE);
  gpio_set_direction(5,GPIO_MODE_OUTPUT); gpio_set_level(5,1);
  vTaskDelay(pdMS_TO_TICKS(300));
  for(int r=0;r<3;r++){ scan(24,23); scan(9,8); vTaskDelay(pdMS_TO_TICKS(500)); }
  printf("done\n");
}
