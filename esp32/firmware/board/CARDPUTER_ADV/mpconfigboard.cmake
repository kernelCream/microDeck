# SnakeByte firmware for the M5Stack Cardputer ADV (ESP32-S3, 8 MB flash, no PSRAM).
set(IDF_TARGET esp32s3)

set(SDKCONFIG_DEFAULTS
    boards/sdkconfig.base
    boards/sdkconfig.flash_qio_80m
    ${MICROPY_BOARD_DIR}/sdkconfig.board
)

# SnakeByte's code, lessons, games and fonts are frozen into flash (see manifest.py).
set(MICROPY_FROZEN_MANIFEST ${MICROPY_BOARD_DIR}/manifest.py)
