# Everything the stock ESP32 firmware freezes (_boot.py filesystem setup, asyncio, ntptime...)
include("$(PORT_DIR)/boards/manifest.py")

# SnakeByte itself. tools/build_firmware.sh stages firmware/pyos (plus generated font data)
# into build-fw/stage before the build.
package("pyos", base_path="$(BOARD_DIR)/../../../build-fw/stage", opt=1)
