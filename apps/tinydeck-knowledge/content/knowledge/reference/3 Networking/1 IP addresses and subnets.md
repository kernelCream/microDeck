# IP addresses and subnets

## IPv4

Four numbers, 0 to 255: `192.168.1.20`. Part names the network, the rest the device on it. The **subnet mask** says where the split is.

## CIDR

`/24` means the first 24 bits are the network.

| CIDR | Mask | Addresses | Usable hosts |
|---|---|---|---|
| /8 | 255.0.0.0 | 16,777,216 | 16,777,214 |
| /16 | 255.255.0.0 | 65,536 | 65,534 |
| /24 | 255.255.255.0 | 256 | 254 |
| /25 | 255.255.255.128 | 128 | 126 |
| /26 | 255.255.255.192 | 64 | 62 |
| /27 | 255.255.255.224 | 32 | 30 |
| /28 | 255.255.255.240 | 16 | 14 |
| /30 | 255.255.255.252 | 4 | 2 |

In each subnet the first address names the network and the last is the **broadcast**: neither can be a device.

*Example:* `192.168.1.0/24` runs from .0 to .255; devices use .1 to .254.

## Private ranges

Used inside homes and offices, never on the open internet:

- `10.0.0.0/8`
- `172.16.0.0/12` (172.16 to 172.31)
- `192.168.0.0/16`

## Special addresses

| Address | Means |
|---|---|
| `127.0.0.1` | this machine (localhost) |
| `0.0.0.0` | every address here (a server listening) |
| `169.254.x.x` | no DHCP answered: the device gave itself one |
| `255.255.255.255` | everyone on this network |

## The pieces of a home network

- **Gateway:** the router; traffic for other networks goes to it (often `.1`).
- **DHCP:** hands out addresses automatically.
- **DNS:** turns names into addresses (`1.1.1.1`, `8.8.8.8`, `9.9.9.9` are public ones).
- **NAT:** lets many private devices share one public address.

## IPv6

Eight groups of hex: `2001:db8::1`. `::` stands for a run of zeros. `::1` is localhost; `fe80::` addresses only work on the local link.
