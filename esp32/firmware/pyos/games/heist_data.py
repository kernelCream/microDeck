# SnakeByte OS - Net Heist mission data. Every host, page and file here is simulated.
# Add a mission by appending a dict to MISSIONS (see the existing ones for the fields).


def _sha(s):
    import hashlib, binascii
    return binascii.hexlify(hashlib.sha256(s.encode()).digest()).decode()


MISSIONS = (
    {'name': 'Lost & Found', 'client': 'Pixel Bakery',
     'brief': "The bakery owner signed a contract asking you to test their office network. "
              "Goal: find the flag on their file server.",
     'net': '10.0.0.0/24', 'scope': ('10.0.0.5', '10.0.0.9'),
     'oos': "10.0.0.1 is the ISP's router. Not theirs, so NOT in the contract.",
     'hosts': {'10.0.0.1': ('isp-router', {53: 'dns', 80: 'http   ISP admin page'}),
               '10.0.0.5': ('bakery-files', {21: 'ftp    anonymous login OK!', 22: 'ssh    OpenSSH 9.6'}),
               '10.0.0.9': ('printer', {80: 'http   printer status', 9100: 'jetdirect printing'})},
     'web': {'10.0.0.9/': "Printer status: READY\nToner: 12%\nNothing secret here, just low toner."},
     'ftp': {'10.0.0.5': {'readme.txt': "Shared staff folder.\nPlease do NOT store passwords here!",
                          'old_backup.txt': "Server login (keep safe!)\nuser: baker\npass: croissant42"}},
     'ssh': {'10.0.0.5': {'baker': 'croissant42'}},
     'files': {'10.0.0.5': {'/home/baker/todo.txt': "buy flour\nfix the printer",
                            '/home/baker/flag.txt': 'FLAG{anonymous_ftp_leaks}'}},
     'hints': ("Recon first: `nmap 10.0.0.0/24` finds the hosts on the network.",
               "Port-scan the file server: `nmap 10.0.0.5`. Anonymous FTP lets ANYONE log in.",
               "`ftp 10.0.0.5`, then `ls` and `cat` the files. Found a login? `ssh baker@10.0.0.5`"),
     'fix': "Anonymous FTP was on and a password sat in a text file. FIX: turn off anonymous "
            "FTP, keep passwords in a password manager, log in with SSH keys."},

    {'name': 'Robots Know', 'client': 'Comic Cave shop',
     'brief': "Comic Cave wants their new web shop tested before launch. Only the web server "
              "is in scope. Goal: read /root/flag.txt.",
     'net': '10.0.1.0/24', 'scope': ('10.0.1.20',),
     'oos': "10.0.1.30 is a staff laptop. Laptops are NOT in the contract.",
     'hosts': {'10.0.1.20': ('shop-web', {22: 'ssh    OpenSSH 9.6', 80: 'http   nginx 1.24'}),
               '10.0.1.30': ('staff-laptop', {445: 'smb    file sharing'})},
     'web': {'10.0.1.20/': "<h1>Comic Cave</h1>\nNew shop coming soon!",
             '10.0.1.20/robots.txt': "User-agent: *\nDisallow: /old-admin/",
             '10.0.1.20/old-admin/': "Old admin panel v1 (do not use)\nConfig backup:\n"
                                     "DB_USER=shop\nDB_PASS=Sp1derman!"},
     'ssh': {'10.0.1.20': {'shop': 'Sp1derman!'}},
     'files': {'10.0.1.20': {'/home/shop/notes.txt': "Flag is in /root/flag.txt\n"
                                                     "I gave myself sudo for cat to read logs ;)",
                             '/root/flag.txt': 'FLAG{robots_txt_is_public}'}},
     'sudo': {'10.0.1.20': ('(root) NOPASSWD: /bin/cat', ('cat',))},
     'hints': ("`nmap 10.0.1.20`, then look at the website: `curl 10.0.1.20`",
               "Sites list folders they want hidden in robots.txt: `curl 10.0.1.20/robots.txt`",
               "That DB password is reused for SSH: `ssh shop@10.0.1.20`. Then try `sudo -l`."),
     'fix': "robots.txt is public, an old admin page leaked a password, and it was reused for "
            "SSH. 'sudo cat' can read ANY file. FIX: delete old pages, never reuse passwords, "
            "give sudo only what's needed."},

    {'name': 'Hash Browns', 'client': 'GameHub studio',
     'brief': "GameHub is launching an online game. Test the API and the database server. "
              "Goal: log in to the database server.",
     'net': '10.0.2.0/24', 'scope': ('10.0.2.7', '10.0.2.8'),
     'oos': "10.0.2.1 is the cloud provider's gateway. Hands off!",
     'hosts': {'10.0.2.1': ('cloud-gw', {443: 'https'}),
               '10.0.2.7': ('game-api', {80: 'http   GameHub API v2'}),
               '10.0.2.8': ('game-db', {22: 'ssh    OpenSSH 9.6', 3306: 'mysql  (filtered)'})},
     'web': {'10.0.2.7/': "GameHub API v2\n<!-- dev: remove /debug before launch! -->",
             '10.0.2.7/debug': "DEBUG MODE ON\nuser table export: /debug/hashes.txt",
             '10.0.2.7/debug/hashes.txt': None},       # filled in at start (real SHA-256)
     'ssh': {'10.0.2.8': {'zoe': 'dragon', 'admin': 'purple-otter-banjo-42'}},
     'files': {'10.0.2.8': {'/home/zoe/flag.txt': 'FLAG{weak_passwords_crack_fast}',
                            '/home/zoe/todo.txt': 'change my password some day'}},
     'hints': ("`nmap 10.0.2.0/24`, then read the API page: `curl 10.0.2.7`. Look at the comment!",
               "Download the leak: `wget 10.0.2.7/debug/hashes.txt`",
               "`crack hashes.txt` tries a wordlist. Then ssh in as whoever you cracked."),
     'fix': "A debug page leaked password hashes and zoe used a dictionary word. admin's long "
            "passphrase survived! FIX: remove debug pages, use slow salted hashes (bcrypt, "
            "argon2) and long passphrases."},

    {'name': 'Default Danger', 'client': 'Hotel Sunrise',
     'brief': "Hotel Sunrise is worried about its smart devices. Test the IoT network. "
              "Goal: get a shell on the lobby camera.",
     'net': '10.0.3.0/24', 'scope': ('10.0.3.2', '10.0.3.3'),
     'oos': "10.0.3.50 is a guest's phone. NEVER touch guest devices!",
     'hosts': {'10.0.3.2': ('lobby-cam', {23: 'telnet IPCam telnetd', 80: 'http   IPCam X200'}),
               '10.0.3.3': ('thermostat', {80: 'http   SmartTherm'}),
               '10.0.3.50': ('guest-phone', {})},
     'web': {'10.0.3.2/': "IPCam X200 - please log in\n<a href=/manual.txt>User manual</a>",
             '10.0.3.2/manual.txt': "IPCam X200 quick start\nDefault login: admin / admin\n"
                                    "Please change it after setup!",
             '10.0.3.3/': "SmartTherm 21.5C\nNo login needed! (uh oh)"},
     'telnet': {'10.0.3.2': {'admin': 'admin'}},
     'files': {'10.0.3.2': {'/home/admin/flag.txt': 'FLAG{change_default_passwords}',
                            '/home/admin/stream.cfg': 'rtsp://0.0.0.0:554/lobby'}},
     'hints': ("`nmap 10.0.3.0/24`, but stay away from the guest's phone!",
               "Telnet is open on the camera. Its web page links a manual: `curl 10.0.3.2/manual.txt`",
               "`telnet 10.0.3.2` and log in with the factory password."),
     'fix': "The camera still had its factory password and plain-text telnet. FIX: change "
            "default passwords, switch telnet off, put IoT devices on their own network."},
)

WORDLIST = ('123456', 'password', 'qwerty', 'letmein', 'iloveyou', 'monkey', 'football',
            'sunshine', 'princess', 'dragon', 'shadow', 'master')

CMDS = ('help', 'scope', 'hint', 'clear', 'nmap', 'curl', 'wget', 'ftp', 'ssh', 'telnet',
        'crack', 'ls', 'cat', 'get', 'whoami', 'id', 'pwd', 'sudo', 'exit')

HELP = ("YOUR KALI BOX\n"
        " scope            what you may test\n"
        " nmap <net|ip>    find hosts / open ports\n"
        " curl <ip>/<path> read a web page\n"
        " wget <ip>/<path> download a file\n"
        " ftp <ip>         FTP login\n"
        " ssh user@<ip>    remote shell\n"
        " telnet <ip>      old plain-text shell\n"
        " crack <file>     wordlist attack\n"
        " ls  cat <file>   your files\n"
        "ON A SERVER: ls cat whoami id sudo -l\n"
        " sudo <cmd>  exit\n"
        "hint (or OPT) if stuck. ESC to quit.")
