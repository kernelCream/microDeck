# SnakeByte OS entry point. Hold G0 (the button on top) for a second right after power-on to
# skip SnakeByte and get the plain MicroPython REPL (holding it *during* power-on enters flash mode).
import sys

try:
    from machine import Pin
    import time
    _b = Pin(0, Pin.IN, Pin.PULL_UP)
    _skip = False
    for _ in range(8):
        if _b.value() == 0:
            _skip = True
            break
        time.sleep_ms(40)
except ImportError:
    _skip = False

if not _skip:
    if sys.platform == 'linux':
        sys.path.insert(0, 'firmware')
    # Wi-Fi first (only if "Wi-Fi at boot" is on). The Cardputer ADV has no PSRAM and
    # MicroPython grows its heap by grabbing the largest free block of system RAM, so once the
    # UI has loaded there is often nothing left for the Wi-Fi driver ("WiFi Out of Memory").
    # Starting it here, while RAM is still free, reserves what it needs. With the setting off
    # the driver is never loaded, which leaves the most RAM for lessons and games.
    try:
        from pyos import prof
        if prof.d.get('wifiboot'):
            import network
            network.WLAN(network.STA_IF).active(True)
            from pyos import hal
            hal.wifi_on = True
    except Exception:
        pass
    try:
        from pyos import boot
        boot.start()
    except KeyboardInterrupt:
        pass
    except Exception as e:
        sys.print_exception(e)
        try:   # show the crash on screen so it's not a silent black display
            from pyos import gfx
            gfx.fill(gfx.rgb(40, 0, 0))
            gfx.text('SnakeByte crashed :(', 4, 4, gfx.rgb(255, 120, 120), gfx.BOLD)
            import io
            s = io.StringIO()
            sys.print_exception(e, s)
            y = 22
            for ln in s.getvalue().split('\n')[-9:]:
                gfx.text(ln[:40], 2, y, gfx.rgb(255, 255, 255))
                y += 11
            from pyos.boot import os as _os
            _os.disp.backlight(100)
            _os.disp.show(gfx.buf)
        except Exception:
            pass
    finally:
        # Detach SnakeByte's terminal hook: a stale dupterm object would hang the
        # USB REPL after the next soft reset.
        try:
            import os
            os.dupterm(None, 0)
        except Exception:
            pass
