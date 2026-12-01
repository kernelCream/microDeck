"""Reset the ESP32-S3 (USB-Serial/JTAG) and print its serial output: serlog.py [seconds] [noreset]"""
import sys, time, serial
secs = float(sys.argv[1]) if len(sys.argv) > 1 else 6
s = serial.Serial()
s.port, s.baudrate, s.timeout = '/dev/ttyACM0', 115200, 0.1
s.dtr = False          # DTR = GPIO0 on the USB-Serial/JTAG: keep it high (normal boot)
s.rts = False
s.open()
if 'noreset' not in sys.argv:
    s.rts = True; time.sleep(0.1)    # RTS = EN: pulse reset
    s.rts = False
t = time.time()
buf = b''
while time.time() - t < secs:
    try:
        d = s.read(4096)
    except serial.SerialException:
        print('\n[port dropped - device re-enumerating]'); time.sleep(1.5)
        s = serial.Serial('/dev/ttyACM0', 115200, timeout=0.1); continue
    if d:
        buf += d
        sys.stdout.write(d.decode('utf-8', 'replace')); sys.stdout.flush()
print('\n[%d bytes]' % len(buf))
