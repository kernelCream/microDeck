# For the scripts here: a python that has esptool. ESP-IDF's if it's installed, or else the repository's own (esp32/tools/venv).
if [ -f "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" ]; then . "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null 2>&1
else PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../../esp32/tools" && pwd)/venv/bin:$PATH"; fi
python -c 'import esptool' 2>/dev/null || { echo "There's no esptool here. INSTALL.md says how to set this computer up."; exit 1; }
