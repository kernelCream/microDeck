import re
def t(f):
    try: return f()
    except re.error: return "error"
P = [r"a+b", r"(a|ab)(c|bcd)(d*)", r"(\w+)@(\w+)\.com", r"^\s*(\d{1,3}(?:\.\d{1,3}){3})\s*$", r"(?P<y>\d{4})-(?P<m>\d\d)", r"<.*?>", r"<.*>", r"x*", r"(a*)*", r"(a*)+b", r"\bfoo\b", r"(?i)HeLLo", r"(?=a)a+", r"(?<=\$)\d+", r"(?<!\$)\b\d+", r"a(?!b)", r"[^a-z\s]+", r"[\w.-]+", r"(.)\1", r"(?:ab){2,3}", r"(?:ab){2,3}?", r"a{,2}", r"a{2", r"é+", r".", r"$", r"^", r"(?m)^\w", r"(?s)a.b", r"a.b", r"|a", r"(a)|b", r"[]a]", r"[a\]]", r"\d+(?:,\d+)*", r"(a(b)?)+", r"\\", r"(?x) a  b # c", r"\B.\B", r"[^\W\d]+", r"(", r")", r"*a", r"a**", r"[b-a]", r"(?P<a>x)(?P=a)", r"\1", r"(?<=a+)b", r"\x41\u0042", r"(a+?)(a*)", r"(?:a|b|c)*?c", r"((((x))))", r"\Aab|b\Z", r"[\d-]+", r"(x)?(y)?z", r"(?i)[A-C]É"]
T = ["", "aab", "abcd", "me: joe@site.com x@y.com", " 192.168.1.1 ", "2026-12-28 1999-01", "<b>bold</b> <i>", "aaab baab", "foo food foo", "hello HELLO", "$12 34 $5", "ab ac", "ABC 12!", "aa bb cd", "ababababab", "a{2", "ééé été", "a\nb\nc", "xx xz yz xyz", "a]b", "1,234,567", "\\n", "AB", "bÉcé"]
for p in P:
    for s in T:
        print(p.encode(), s.encode(), t(lambda: re.findall(p, s)), t(lambda: re.sub(p, "-", s)), t(lambda: re.split(p, s)), t(lambda: [m.span() for m in re.finditer(p, s)]), t(lambda: bool(re.fullmatch(p, s))), t(lambda: (lambda m: m and (m.span(), m.groups(), m.lastindex))(re.match(p, s))))
print(re.sub(r"(\w)(\w)", r"\2\1<\g<1>>", "abcd"), re.sub("a", lambda m: m.group().upper(), "banana", count=2), re.subn("a", "", "banana"))
print(re.search(r"(?P<k>\w+)=(?P<v>\w+)", "x: a=1").groupdict() == {"k": "a", "v": "1"}, re.escape("a.b*c"), re.findall(rb"\w+", b"ab \xff cd"), re.split(",", "a,b,c", 1))
