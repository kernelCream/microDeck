# Files and permissions

## Reading ls -l

```
-rwxr-xr-- 1 ana staff 4096 Mar 3 report.sh
```

- The first character: `-` a file, `d` a folder, `l` a link.
- Then three groups of three: the **owner** (ana), the **group** (staff), **everyone else**.
- `r` read, `w` write, `x` run (for a folder: may enter it).

Here: ana can read, write and run it; staff can read and run; others can only read.

## Numbers for permissions

Each group is a sum: **r = 4, w = 2, x = 1**.

| Number | Means |
|---|---|
| 7 | rwx |
| 6 | rw- |
| 5 | r-x |
| 4 | r-- |
| 0 | --- |

- `chmod 755 script.sh`: owner everything, others read and run
- `chmod 644 notes.txt`: owner read and write, others read
- `chmod 600 key`: private to the owner
- `chmod +x script.sh`: make it runnable

## Owners

- `chown ana file`: give it to ana
- `chown -R ana:staff dir`: a folder and everything in it
- `sudo` runs one command as the administrator (root). Use it only when you must.

## Where things live

| Folder | Holds |
|---|---|
| `/home/you` | your files (`~`) |
| `/etc` | settings |
| `/var/log` | logs |
| `/usr/bin` | programs |
| `/tmp` | scratch, emptied on restart |
| `/dev` | devices (`/dev/ttyUSB0` is a serial adapter) |
| `/mnt`, `/media` | other disks |

## Hidden files

A name starting with a dot is hidden: `.bashrc`, `.ssh/`. `ls -a` shows them.

## Serial ports

To use `/dev/ttyUSB0` or `/dev/ttyACM0` without `sudo`, join the dialout group:
`sudo usermod -aG dialout $USER`, then log out and in.
