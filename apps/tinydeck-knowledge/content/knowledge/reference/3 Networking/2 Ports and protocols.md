# Ports and protocols

A **port** is a numbered door on a machine; each service listens at its own.

## Well-known ports

| Port | Service |
|---|---|
| 20, 21 | FTP |
| 22 | SSH, SFTP |
| 23 | Telnet (unencrypted) |
| 25 | SMTP (sending mail) |
| 53 | DNS |
| 67, 68 | DHCP |
| 80 | HTTP |
| 123 | NTP (time) |
| 143, 993 | IMAP, IMAP over TLS |
| 443 | HTTPS |
| 445 | SMB (Windows sharing) |
| 1883, 8883 | MQTT, MQTT over TLS |
| 3306 | MySQL |
| 3389 | Remote Desktop |
| 5353 | mDNS (`name.local`) |
| 8080 | HTTP, alternative |

## TCP and UDP

- **TCP:** a connection; everything arrives, in order, or you're told. Web, mail, SSH.
- **UDP:** single packets, no promises; fast. DNS, video calls, games, time.

## The layers

| Layer | Examples |
|---|---|
| Application | HTTP, DNS, SSH, MQTT |
| Transport | TCP, UDP |
| Internet | IP, ICMP (ping) |
| Link | Ethernet, Wi-Fi |

## HTTP status codes

| Code | Means |
|---|---|
| 200 | OK |
| 301, 302 | moved |
| 304 | not changed (use your copy) |
| 400 | bad request |
| 401, 403 | not signed in, not allowed |
| 404 | not found |
| 429 | too many requests |
| 500 | the server failed |
| 503 | the server is busy or down |

## Wi-Fi bands

- **2.4 GHz:** reaches further, through walls; crowded. Channels 1, 6 and 11 don't overlap.
- **5 GHz:** faster, shorter range, many more channels.
- Microcontrollers like the ESP32 usually only speak 2.4 GHz.
