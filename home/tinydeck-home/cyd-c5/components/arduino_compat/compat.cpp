#include "Arduino.h"
#include "WiFi.h"
#include "driver/uart.h"
#include "driver/usb_serial_jtag.h"
#include "driver/temperature_sensor.h"
#include "esp_heap_caps.h"
#include "esp_mac.h"
#include "esp_flash.h"
#include "esp_psram.h"
#include "esp_clk_tree.h"
#include "esp_private/esp_clk.h"
#include "esp_ota_ops.h"
#include "esp_image_format.h"
#include "esp_idf_version.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "freertos/stream_buffer.h"
#include "sdkconfig.h"
#include "nvs.h"
#include <vector>

HardwareSerial Serial;
EspClass ESP;
WiFiClass WiFi;

// ---------------------------------------------------------------- pins, clocks, temperature
void pinMode(int pin, int mode)
{
    gpio_config_t io = {};
    io.pin_bit_mask = 1ULL << pin;
    io.mode = mode == OUTPUT ? GPIO_MODE_OUTPUT : GPIO_MODE_INPUT;
    io.pull_up_en = mode == INPUT_PULLUP ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
    gpio_config(&io);
}
uint32_t getCpuFrequencyMhz() { return (uint32_t)(esp_clk_cpu_freq() / 1000000); }
uint32_t getApbFrequency() { return (uint32_t)esp_clk_apb_freq(); }
uint32_t getXtalFrequencyMhz() { return (uint32_t)(esp_clk_xtal_freq() / 1000000); }

float temperatureRead()
{
    static temperature_sensor_handle_t h;
    static bool tried;
    if (!tried) {
        tried = true;
        temperature_sensor_config_t c = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
        if (temperature_sensor_install(&c, &h) != ESP_OK || temperature_sensor_enable(h) != ESP_OK) h = nullptr;
    }
    float t = -100;
    if (h) temperature_sensor_get_celsius(h, &t);
    return t;
}

// ---------------------------------------------------------------- the link: UART0, and USB for tests
static StreamBufferHandle_t s_usb_rx;
static volatile bool s_usb_link, s_usb_mute;
#define LINK_UART UART_NUM_0
#define LINK_TX 11
#define LINK_RX 12

void HardwareSerial::begin(uint32_t baud)
{
    if (_ok) uart_driver_delete(LINK_UART);
    // which way round the connector's pins are wired: Home tries both and keeps the one that works
    nvs_handle_t h;
    if (nvs_open("c5link", NVS_READONLY, &h) == ESP_OK) {
        uint32_t sw = 0;
        if (nvs_get_u32(h, "swap", &sw) == ESP_OK && sw) _rx = LINK_TX, _tx = LINK_RX;
        nvs_close(h);
    }
    uart_config_t c = {};
    c.baud_rate = (int)baud;
    c.data_bits = UART_DATA_8_BITS;
    c.parity = UART_PARITY_DISABLE;
    c.stop_bits = UART_STOP_BITS_1;
    c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    c.source_clk = UART_SCLK_DEFAULT;
    _ok = uart_driver_install(LINK_UART, (int)_rxsize, 4096, 0, nullptr, 0) == ESP_OK && uart_param_config(LINK_UART, &c) == ESP_OK &&
          uart_set_pin(LINK_UART, _tx, _rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) == ESP_OK;
}

int HardwareSerial::available()
{
    if (_cpos < _clen) return _clen - _cpos;
    size_t n = 0;
    if (_ok) uart_get_buffered_data_len(LINK_UART, &n);
    if (!n && s_usb_rx) n = xStreamBufferBytesAvailable(s_usb_rx);
    return (int)n;
}

int HardwareSerial::read()
{
    if (_cpos >= _clen) {
        _cpos = _clen = 0;
        int n = _ok ? uart_read_bytes(LINK_UART, _cache, sizeof _cache, 0) : 0;
        if (n > 0) _rxbytes += n;
        if (n <= 0 && s_usb_rx) n = (int)xStreamBufferReceive(s_usb_rx, _cache, sizeof _cache, 0);
        if (n <= 0) return -1;
        _clen = n;
    }
    return _cache[_cpos++];
}

size_t HardwareSerial::write(const uint8_t *p, size_t n)
{
    if (_ok) uart_write_bytes(LINK_UART, p, n);
    if (s_usb_link && !s_usb_mute) usb_serial_jtag_write_bytes(p, n, pdMS_TO_TICKS(20));
    return n;
}

void HardwareSerial::setPins(int rx, int tx)
{
    if (rx == _rx && tx == _tx) return;
    _rx = rx, _tx = tx;
    if (!_ok) return;
    // both back to inputs first, so the two never drive the same wire for a moment
    gpio_reset_pin((gpio_num_t)LINK_TX);
    gpio_reset_pin((gpio_num_t)LINK_RX);
    gpio_set_direction((gpio_num_t)LINK_TX, GPIO_MODE_INPUT);
    gpio_set_direction((gpio_num_t)LINK_RX, GPIO_MODE_INPUT);
    uart_set_pin(LINK_UART, tx, rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    uart_flush_input(LINK_UART);
    _cpos = _clen = 0;
}

void HardwareSerial::flush()
{
    if (_ok) uart_wait_tx_done(LINK_UART, pdMS_TO_TICKS(100));
}

// a test command typed on the USB console (a line of text); the firmware may provide it
extern "C" __attribute__((weak)) void usb_command(const char *line) { (void)line; }

static void usb_task(void *)
{
    char line[96];
    int n = 0;
    uint8_t b[64];
    int hdr = 0;
    for (;;) {
        int k = usb_serial_jtag_read_bytes(b, sizeof b, pdMS_TO_TICKS(20));
        for (int i = 0; i < k; i++) {
            uint8_t c = b[i];
            // a link frame's first two bytes: from now on the USB port is a link too
            if (hdr == 0 && c == 0xA5) hdr = 1;
            else if (hdr == 1) { if (c == 0x48) s_usb_link = true; hdr = c == 0xA5 ? 1 : 0; }
            if (c == '\n' || c == '\r') {
                line[n] = 0;
                if (n) usb_command(line);
                n = 0;
            } else if (c >= 0x20 && c < 0x7F && n < (int)sizeof line - 1) line[n++] = (char)c;
            else n = 0;   // binary: not a command
        }
        if (k > 0) xStreamBufferSend(s_usb_rx, b, k, pdMS_TO_TICKS(50));
    }
}

void usb_link_start()
{
    usb_serial_jtag_driver_config_t c = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    c.rx_buffer_size = 4096;
    c.tx_buffer_size = 8192;
    if (usb_serial_jtag_driver_install(&c) != ESP_OK) return;
    s_usb_rx = xStreamBufferCreate(8192, 1);
    xTaskCreate(usb_task, "usb_link", 4096, nullptr, 5, nullptr);
}
bool usb_link_active() { return s_usb_link; }
void usb_link_mute(bool m) { s_usb_mute = m; }

// ---------------------------------------------------------------- ESP
const char *EspClass::getChipModel() { return CONFIG_IDF_TARGET == std::string("esp32c5") ? "ESP32-C5" : CONFIG_IDF_TARGET; }
uint32_t EspClass::getFreeHeap() { return (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL); }
uint32_t EspClass::getMinFreeHeap() { return (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL); }
uint64_t EspClass::getEfuseMac()
{
    uint8_t m[6] = {};
    esp_efuse_mac_get_default(m);
    uint64_t v = 0;
    for (int i = 0; i < 6; i++) v |= (uint64_t)m[i] << (8 * i);
    return v;
}
FlashMode_t EspClass::getFlashChipMode()
{
#if CONFIG_ESPTOOLPY_FLASHMODE_QIO
    return FM_QIO;
#elif CONFIG_ESPTOOLPY_FLASHMODE_QOUT
    return FM_QOUT;
#elif CONFIG_ESPTOOLPY_FLASHMODE_DIO
    return FM_DIO;
#else
    return FM_DOUT;
#endif
}
uint32_t EspClass::getFlashChipSpeed()
{
#if CONFIG_ESPTOOLPY_FLASHFREQ_80M
    return 80000000;
#else
    return 40000000;
#endif
}
uint32_t EspClass::getFlashChipSize()
{
    uint32_t s = 0;
    esp_flash_get_size(NULL, &s);
    return s;
}
uint32_t EspClass::getPsramSize() { return esp_psram_is_initialized() ? (uint32_t)esp_psram_get_size() : 0; }
uint32_t EspClass::getSketchSize()
{
    const esp_partition_t *p = esp_ota_get_running_partition();
    if (!p) return 0;
    esp_partition_pos_t pos = {p->address, p->size};
    esp_image_metadata_t md = {};
    return esp_image_get_metadata(&pos, &md) == ESP_OK ? md.image_len : 0;
}
const char *EspClass::getSdkVersion() { return esp_get_idf_version(); }

// ---------------------------------------------------------------- WiFi
static bool s_wifi_init, s_scanning, s_scan_done;
static std::vector<wifi_ap_record_t> s_aps;

static void wifi_event(void *, esp_event_base_t base, int32_t id, void *)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) s_scan_done = true;
}

bool WiFiClass::mode(WiFiMode_t m)
{
    if (m == WIFI_OFF) {
        if (s_wifi_init) esp_wifi_stop();
        s_scanning = false;
        return true;
    }
    if (!s_wifi_init) {
        esp_netif_init();
        esp_event_loop_create_default();
        esp_netif_create_default_wifi_sta();
        wifi_init_config_t c = WIFI_INIT_CONFIG_DEFAULT();
        if (esp_wifi_init(&c) != ESP_OK) return false;
        esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, nullptr);
        esp_wifi_set_storage(WIFI_STORAGE_RAM);
        s_wifi_init = true;
    }
    esp_wifi_set_mode(WIFI_MODE_STA);
    return esp_wifi_start() == ESP_OK;
}

bool WiFiClass::disconnect() { return s_wifi_init && esp_wifi_disconnect() == ESP_OK; }

int16_t WiFiClass::scanNetworks(bool async, bool show_hidden)
{
    if (!s_wifi_init) return WIFI_SCAN_FAILED;
    wifi_scan_config_t c = {};
    c.show_hidden = show_hidden;
    s_scan_done = false;
    if (esp_wifi_scan_start(&c, false) != ESP_OK) return WIFI_SCAN_FAILED;
    s_scanning = true;
    if (async) return WIFI_SCAN_RUNNING;
    while (!s_scan_done) vTaskDelay(pdMS_TO_TICKS(20));
    return scanComplete();
}

int16_t WiFiClass::scanComplete()
{
    if (!s_scanning) return (int16_t)s_aps.size();
    if (!s_scan_done) return WIFI_SCAN_RUNNING;
    s_scanning = false;
    uint16_t n = 0;
    esp_wifi_scan_get_ap_num(&n);
    s_aps.resize(n);
    if (n) esp_wifi_scan_get_ap_records(&n, s_aps.data());
    s_aps.resize(n);
    return (int16_t)n;
}

void WiFiClass::scanDelete() { s_aps.clear(); s_aps.shrink_to_fit(); }
std::string WiFiClass::SSID(int i) { return i >= 0 && i < (int)s_aps.size() ? std::string((const char *)s_aps[i].ssid) : std::string(); }
const uint8_t *WiFiClass::BSSID(int i)
{
    static const uint8_t z[6] = {};
    return i >= 0 && i < (int)s_aps.size() ? s_aps[i].bssid : z;
}
int32_t WiFiClass::channel(int i) { return i >= 0 && i < (int)s_aps.size() ? s_aps[i].primary : 0; }
int32_t WiFiClass::RSSI(int i) { return i >= 0 && i < (int)s_aps.size() ? s_aps[i].rssi : 0; }
wifi_auth_mode_t WiFiClass::encryptionType(int i) { return i >= 0 && i < (int)s_aps.size() ? s_aps[i].authmode : WIFI_AUTH_OPEN; }
