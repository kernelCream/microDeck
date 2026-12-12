# Network troubleshooting

Work from your own machine outwards.

## 1. Am I connected at all?

- Wi-Fi joined, or the cable's light on?
- `ip addr` (Linux), `ipconfig` (Windows): do you have an address?
- An address starting `169.254` means **no DHCP**: the router didn't answer.

## 2. Can I reach the router?

`ip route` shows the gateway. Then `ping 192.168.1.1` (yours may differ).

No answer: the problem is between you and the router. Move closer, try a cable, restart the router.

## 3. Can I reach the internet?

`ping 1.1.1.1` tests the internet without names.

- Works: the line is up. Go to step 4.
- Fails: the router's connection to the provider is down.

## 4. Do names work?

`ping example.com` or `nslookup example.com`.

If addresses work but names don't, it's **DNS**. Try another DNS server, such as 1.1.1.1 or 9.9.9.9.

## 5. Is it the service?

- `curl -I https://example.com`: does the web server answer?
- `nc -zv host 22`: is a port open?
- `traceroute host` (`tracert` on Windows): where the path stops.

## Handy commands

| Command | Shows |
|---|---|
| `ip addr` | your addresses |
| `ip route` | the gateway |
| `ss -tulpn` | what's listening here |
| `nmcli dev wifi` | Wi-Fi networks nearby (Linux) |
| `arp -a` | devices seen on the network |

## Common causes

- **Two devices with one address:** connections drop on and off.
- **Wrong Wi-Fi band:** a 2.4 GHz-only device can't see a 5 GHz network.
- **Captive portals** (hotels, cafés): a sign-in page must be opened in a browser first.
- **The clock is wrong:** secure (HTTPS) connections fail on a device whose date is far off.
