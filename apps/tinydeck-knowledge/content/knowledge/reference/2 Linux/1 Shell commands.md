# Shell commands

The everyday commands of a Linux (or macOS) terminal. `man command` explains any of them in full.

## Moving around

| Command | Does |
|---|---|
| `pwd` | where am I |
| `ls -la` | list everything here, with details |
| `cd dir` | go into a folder |
| `cd ..` | up one level |
| `cd ~` | home |
| `cd -` | back to the last folder |

## Files and folders

| Command | Does |
|---|---|
| `cp a b` | copy (`-r` for folders) |
| `mv a b` | move or rename |
| `rm file` | delete (no bin: it's gone) |
| `rm -r dir` | delete a folder and all in it |
| `mkdir -p a/b/c` | make folders |
| `touch file` | make an empty file |
| `ln -s target name` | a shortcut (symbolic link) |

## Reading files

- `cat file`: all of it
- `less file`: page through (`q` quits, `/word` searches)
- `head -n 20 file`, `tail -n 20 file`: the start, the end
- `tail -f log`: follow a log as it grows
- `wc -l file`: count lines

## Finding things

- `find . -name "*.txt"`: files by name, from here down
- `grep -rn "word" .`: lines containing a word, in every file
- `grep -i`: ignore case; `grep -v`: lines *without* it
- `which python3`: where a program is

## Pipes and redirection

- `a | b`: a's output into b. `ls | wc -l` counts files
- `> file` writes output to a file, `>> file` adds to it
- `2>&1`: errors too
- `cmd1 && cmd2`: the second only if the first worked

## Processes

- `ps aux | grep name`: find a running program
- `top` or `htop`: what's using the CPU
- `kill 1234`, `kill -9 1234`: stop one (the second can't be ignored)
- `Ctrl C` stops the program in front; `Ctrl Z` pauses it, `bg` lets it carry on behind

## Disks and space

- `df -h`: free space on each disk
- `du -sh *`: how big each thing here is
- `lsblk`: disks and partitions
- `sudo mount /dev/sdb1 /mnt`: attach one

## Archives

- `tar czf out.tar.gz dir`: pack and compress
- `tar xzf file.tar.gz`: unpack
- `zip -r out.zip dir`, `unzip file.zip`

## Shortcuts in the terminal

- `Tab` completes names; twice lists the choices
- `↑` the last command; `Ctrl R` searches the history
- `Ctrl A` / `Ctrl E`: start / end of the line
- `!!` the last command again: `sudo !!`
