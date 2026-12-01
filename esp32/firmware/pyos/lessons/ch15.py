# Chapter 15 - Networks (needs Wi-Fi for the hands-on parts)
LESSONS = (
    ("Wi-Fi recon", (
        ('t', "Your Cardputer has Wi-Fi! The `network` module controls it. A scan lists nearby "
              "networks: name (SSID), signal strength (RSSI, dBm) and channel.\n\nDefenders scan "
              "to find rogue access points pretending to be the real Wi-Fi."),
        ('ex', "import network\nw = network.WLAN(network.STA_IF)\nw.active(True)\nfor n in w.scan()[:6]:\n"
               "    print(n[3], 'dBm', n[0].decode())",
         "Closer to 0 dBm = stronger signal. -30 is great, -90 is barely there."),
        ('do', "Count the networks around you: store len(w.scan()) in n. (Or use the scan() toolbox!)",
         "isa('n', int)", "n = len(w.scan())", "#SKIP needs wifi"),
        ('q', "Which signal is strongest?", ("-85 dBm", "-40 dBm", "-70 dBm"), 1,
         "Closer to zero is stronger."),
    )),
    ("Getting online", (
        ('t', "Connect with `wifi('MySSID', 'password')` (my toolbox shortcut) or "
              "`w.connect(ssid, pw)`. Then `w.ifconfig()` shows: your IP, subnet mask, "
              "gateway (router) and DNS server.\n\nIPs like 192.168.x.x and 10.x.x.x are private."),
        ('ex', "import network\nw = network.WLAN(network.STA_IF)\nprint('connected:', w.isconnected())\n"
               "print(w.ifconfig())", "Not connected? Use Settings > Wi-Fi or the wifi() function."),
        ('do', "Store your IP address string in ip (it's ifconfig()[0]).",
         "isa('ip', str) and v('ip').count('.') == 3 and v('ip') != '0.0.0.0'",
         "ip = w.ifconfig()[0]  (connect first!)", "#SKIP needs wifi"),
        ('q', "Which IP is private (inside your home network)?", ("8.8.8.8", "192.168.1.20", "142.250.1.1"), 1,
         "192.168.0.0/16 is a private range used by home routers."),
    )),
    ("DNS and HTTP", (
        ('t', "DNS turns names into IP addresses: `socket.getaddrinfo('example.com', 80)`.\n\n"
              "HTTP is just text over a TCP socket! Connect to port 80, send a request, read the "
              "reply. Every website works like this (plus TLS encryption for https)."),
        ('ex', "import socket\nai = socket.getaddrinfo('example.com', 80)[0][-1]\nprint('IP:', ai)\n"
               "s = socket.socket()\ns.connect(ai)\ns.send(b'GET / HTTP/1.0\\r\\nHost: example.com\\r\\n\\r\\n')\n"
               "print(s.recv(120).decode())\ns.close()", "Needs Wi-Fi. That first line is the HTTP status."),
        ('do', "Use the requests module: r = requests.get('http://example.com') and print r.status_code.",
         "said('200')", "import requests then r = requests.get(...) and print(r.status_code)",
         "#SKIP needs wifi"),
        ('q', "What does DNS do?", ("Encrypts traffic", "Turns names into IPs", "Blocks viruses"), 1,
         "It's the internet's phone book."),
    )),
    ("Port checking (with permission!)", (
        ('t', "A port scanner tries to connect to ports to see which services are listening. "
              "Network admins use it to audit THEIR OWN networks.\n\nIMPORTANT: scanning "
              "systems you don't own or have written permission to test can be illegal. "
              "Only scan your own devices - like your router."),
        ('ex', "import socket\ndef is_open(host, port):\n    s = socket.socket()\n    s.settimeout(0.5)\n    try:\n"
               "        s.connect(socket.getaddrinfo(host, port)[0][-1])\n        return True\n    except OSError:\n"
               "        return False\n    finally:\n        s.close()\n\nprint(is_open('example.com', 80))",
         "OSError means closed, filtered or timed out."),
        ('do', "Using is_open, check ports 53, 80 and 443 on YOUR router (the gateway: w.ifconfig()[2]) "
               "and collect the open ones in a list called open_ports.",
         "isa('open_ports', list)", "gw = w.ifconfig()[2]; open_ports = [p for p in (53, 80, 443) if is_open(gw, p)]",
         "#SKIP needs wifi"),
        ('t', "Seeing port 80 open on your router means its admin page is reachable. Make sure "
              "it has a strong, non-default password! You just did a mini security audit."),
        ('q', "When is port scanning OK?", ("Any website, it's public", "Only systems you own or are authorised to test", "At night"), 1,
         "Authorisation is everything in security work."),
    )),
)
