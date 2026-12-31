# Chapter 11 - Bits & bytes (the cyber journey begins)
LESSONS = (
    ("Thinking in binary", (
        ('t', "Welcome to the cyber chapters! Computers only know 0 and 1 - bits. 8 bits make "
              "a byte (0-255).\n\nBinary 1011 = 8 + 0 + 2 + 1 = 11. Each place doubles: 1, 2, 4, "
              "8, 16, 32, 64, 128."),
        ('ex', "print(bin(11))\nprint(int('1011', 2))\nprint('{:08b}'.format(5))",
         "0b means binary. '{:08b}' shows 8 binary digits with leading zeros."),
        ('do', "Convert 200 to binary using bin().", "res == '0b11001000' or said('11001000')",
         "bin(200)", "bin(200)"),
        ('q', "What is binary 1111 in decimal?", ("15", "16", "1111"), 0, "8 + 4 + 2 + 1 = 15."),
    )),
    ("Hexadecimal", (
        ('t', "Hex (base 16) is binary's best friend: 0-9 then a-f. One hex digit = 4 bits, "
              "so a byte is exactly 2 hex digits: 0x00 to 0xff.\n\nYou'll see hex in MAC "
              "addresses, colours (#ff00ff), memory dumps and hashes."),
        ('ex', "print(hex(255))\nprint(int('ff', 16))\nprint(0x41, chr(0x41))\nprint(b'Hi!'.hex())",
         ".hex() shows raw bytes as hex - that's how hackers look at data."),
        ('do', "What is 0xC0FFEE in decimal? Just type it in.", "res == 12648430",
         "Type 0xC0FFEE and press ENTER.", "0xC0FFEE"),
        ('q', "How many bits in one hex digit?", ("2", "4", "8"), 1, "16 values = 2^4."),
    )),
    ("Bitwise operators", (
        ('t', "Operators that work bit by bit:\n`&` AND   `|` OR   `^` XOR\n`<<` shift left   `>>` shift right\n\n"
              "Example: permissions as bits - read=4, write=2, exec=1. `rw = 4 | 2` = 6."),
        ('ex', "perms = 0b110\nprint('can write:', perms & 0b010 != 0)\nprint('can exec:', perms & 0b001 != 0)\n"
               "print(1 << 4, 256 >> 2)", "Linux file permissions (chmod 755) work exactly like this!"),
        ('t', "XOR is the star of cryptography. Its magic property:\n\n`a ^ k ^ k == a`\n\n"
              "XOR with a key scrambles data; XOR with the same key again unscrambles it."),
        ('do', "Compute 0b1100 ^ 0b1010 (XOR of 12 and 10).", "res == 6 and '^' in src",
         "Type 0b1100 ^ 0b1010", "0b1100 ^ 0b1010"),
        ('q', "What is 42 ^ 7 ^ 7?", ("42", "0", "56"), 0, "XORing twice with the same key cancels out."),
    )),
    ("Bytes and characters", (
        ('t', "Text is stored as numbers. ASCII: 'A'=65, 'a'=97, '0'=48.\n\n`ord('A')` -> 65\n"
              "`chr(65)` -> 'A'\n`'hi'.encode()` -> b'hi' (bytes)\n`b'hi'.decode()` -> 'hi'"),
        ('ex', "data = 'Cyber'.encode()\nprint(data, list(data))\nprint(bytes([72, 105]).decode())",
         "A bytes object is like a list of numbers 0-255."),
        ('do', "Make codes: a list of the ord() values of each letter in 'HACK'.",
         "v('codes') == [72, 65, 67, 75]", "codes = [ord(c) for c in 'HACK']",
         "codes = [ord(c) for c in 'HACK']"),
        ('q', "chr(ord('a') + 1) is?", ("'b'", "98", "'a1'"), 0,
         "ord('a') is 97, +1 = 98, chr(98) = 'b'. This trick powers the Caesar cipher!"),
    )),
)
