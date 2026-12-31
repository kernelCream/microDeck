#!/usr/bin/env python3
"""Hardware address makers for `nmap`, `arp` and the network apps: IEEE's public list (as systemd ships it), packed into
os/net/oui.inc. Makers with a single block are left out; that keeps it to what's found in real networks."""
import re, sys, collections
src = sys.argv[1] if len(sys.argv) > 1 else '/usr/lib/udev/hwdb.d/20-OUI.hwdb'
DROP = r'\b(inc|incorporated|corp|corporation|co|company|ltd|limited|llc|gmbh|ag|s\.?a\.?|b\.?v\.?|plc|pte|pty|kg|oy|ab|srl|s\.?p\.?a\.?|technologies|technology|international|electronics|communications?|systems?|networks?|industrial|industries|holdings?|group|mfg|mfc|manufacturing|enterprise|semiconductor|telecommunication|telecom|mobile|precision|ind|the|trading|digital|computer|products?|solutions?|devices?|development|shenzhen|hangzhou|beijing|shanghai|guangdong|chengdu|dongguan|sichuan|nanjing|kunshan|hui ?zhou|chongqing|fuzhou|xiamen|wuhan|wistron neweb|americas?|usa|china|taiwan|japan|korea|deutschland)\b\.?'
KEEP = {'espressif': 'Espressif', 'apple': 'Apple', 'samsung': 'Samsung', 'huawei device': 'Huawei', 'huawei': 'Huawei', 'intel': 'Intel', 'cisco': 'Cisco', 'raspberry': 'Raspberry Pi', 'hon hai': 'Foxconn',
        'amazon': 'Amazon', 'google': 'Google', 'xiaomi': 'Xiaomi', 'tp-link': 'TP-Link', 'zte': 'ZTE', 'hewlett packard': 'HP', 'hp inc': 'HP', 'lg electronics': 'LG', 'sony': 'Sony', 'microsoft': 'Microsoft',
        'ubiquiti': 'Ubiquiti', 'netgear': 'Netgear', 'arris': 'Arris', 'd-link': 'D-Link', 'asustek': 'ASUS', 'realtek': 'Realtek', 'murata': 'Murata', 'azurewave': 'AzureWave', 'liteon': 'Liteon', 'lite-on': 'Liteon',
        'tuya': 'Tuya', 'sonos': 'Sonos', 'roku': 'Roku', 'texas instruments': 'Texas Instruments', 'vmware': 'VMware', 'dell': 'Dell', 'motorola': 'Motorola', 'oneplus': 'OnePlus', 'oppo': 'Oppo', 'vivo': 'Vivo',
        'nintendo': 'Nintendo', 'signify': 'Philips Hue', 'philips lighting': 'Philips Hue', 'avm ': 'AVM Fritz', 'sagemcom': 'Sagemcom', 'technicolor': 'Technicolor', 'hikvision': 'Hikvision', 'dahua': 'Dahua', 'synology': 'Synology',
        'brother': 'Brother', 'seiko epson': 'Epson', 'canon': 'Canon', 'juniper': 'Juniper', 'aruba': 'Aruba', 'ruckus': 'Ruckus', 'mikrotik': 'MikroTik', 'routerboard': 'MikroTik', 'fortinet': 'Fortinet', 'nokia': 'Nokia', 'honor device': 'Honor', 'quectel': 'Quectel', 'vantiva': 'Vantiva', 'sky uk': 'Sky'}
def clean(n):
    l = n.lower()
    for k, v in KEEP.items():
        if l.startswith(k) or (' ' + k) in l: return v
    m = re.sub(r'\(.*?\)', ' ', n); m = re.sub(DROP, ' ', m, flags=re.I); m = re.sub(r'[,;]+', ' ', m)
    m = re.sub(r'\s+', ' ', m).strip(' .-&') or n
    if m.isupper() and len(m) > 4: m = m.title()
    return m[:18].strip().encode('ascii', 'ignore').decode()
t = open(src, encoding='utf8').read()
rows = [(int(a, 16), clean(b)) for a, b in re.findall(r'^OUI:([0-9A-F]{6})\*\n ID_OUI_FROM_DATABASE=(.*)$', t, re.M)]
cnt = collections.Counter(n for _, n in rows)
rows = sorted((p, n) for p, n in rows if (cnt[n] >= 3 or n in KEEP.values()) and n != 'IEEE Registration' and n != 'Private')
names = [n for n, _ in collections.Counter(n for _, n in rows).most_common()]
ix = {n: i for i, n in enumerate(names)}
# blocks of 64: the first prefix whole, then steps and name numbers as variable-length numbers
out, starts, prev = bytearray(), [], 0
def var(v):
    while v >= 128: out.append(v & 127 | 128); v >>= 7
    out.append(v)
for i, (p, n) in enumerate(rows):
    if i % 64 == 0: starts.append((p, len(out))); prev = p
    var(p - prev); var(ix[n]); prev = p
nm, off = bytearray(), []
for n in names: off.append(len(nm)); nm += n.encode() + b'\0'
def arr(t, name, v, per=24): return f'static const {t} {name}[] = {{\n' + ''.join('    ' + ','.join(str(x) for x in v[i:i+per]) + ',\n' for i in range(0, len(v), per)) + '};\n'
with open('os/net/oui.inc', 'w') as f:
    f.write('// Made by tools/mkoui.py from the IEEE\'s public list of address blocks.\n')
    f.write(arr('uint32_t', 'OUI_START', [x for s in starts for x in s]))
    f.write(f'constexpr int OUI_N = {len(rows)};\n')
    f.write(arr('uint8_t', 'OUI_DATA', list(out)) + arr('uint8_t', 'OUI_NAMES', list(nm)) + arr('uint32_t' if len(nm) > 65535 else 'uint16_t', 'OUI_NAME_AT', off))
print(len(rows), 'blocks,', len(names), 'makers,', (len(out) + len(nm) + len(starts) * 8 + len(off) * 2) // 1024, 'KB')
