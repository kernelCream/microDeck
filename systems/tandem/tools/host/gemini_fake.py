#!/usr/bin/env python3
"""A pretend Gemini for MicroAI's checks and pictures, on this computer's own address only: gemini_fake.py PORT [LOG].
What it does depends on words in the question: busy, daily, silent, allbusy, gone, drop, slow, refuse, endless, nothing. The key "wrong..." isn't valid."""
import json, random, sys, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

SKY = """The sky is blue because air scatters **blue light** far more than red: it's called *Rayleigh scattering*.

- Sunlight holds every colour
- Short waves bounce off air molecules, about 1/λ⁴
- So blue reaches your eyes from everywhere → a blue sky

At sunset the light crosses more air, the blue is gone, and what's left is **orange and red**."""
CODE = """Loop over the files and use `mv`:

```bash
for f in *.jpeg; do
    mv "$f" "${f%.jpeg}.jpg"
done
```

1. `*.jpeg` matches every file that ends so
2. `${f%.jpeg}` cuts the ending off

> Try it with `echo mv` first: it only shows what would happen.
"""
TABLE = """## Three good ones

| Board | RAM | Good for |
|---|---:|---|
| ESP32-S3 | 512 KB | Screens, USB |
| ESP32-C3 | 400 KB | Small and cheap |
| RP2350 | 520 KB | Exact timing |

### What to check
- [x] It has enough pins
- [ ] There's a driver for your display
  - look for its chip, such as `ILI9341`

---
More in the [data sheets](https://example.com/chips). 🎉
"""

def answer(q):
    q = q.lower()
    return CODE if "rename" in q else TABLE if "board" in q else SKY if "sky" in q else "**Yes**: " + q[:60] + "\n\nThat's *all* there is to say."

class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *a): pass
    def fail(self, code, status, text, more=""):
        b = json.dumps([{"error": {"code": code, "message": text, "status": status, "details": more}}]).encode()
        self.send_response(code); self.send_header("Content-Type", "application/json"); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
    def do_POST(self):
        raw = self.rfile.read(int(self.headers["Content-Length"]))
        try:
            r = json.loads(raw.decode("utf-8")); m = r["model"]; q = r["messages"][-1]["content"]
            assert r["stream"] is True and r["messages"][0]["role"] == "system" and r["messages"][-1]["role"] == "user"
        except Exception as e:
            return self.fail(400, "INVALID_ARGUMENT", "bad request: %r" % e)
        if len(sys.argv) > 2:
            with open(sys.argv[2], "a") as f: f.write(json.dumps({"path": self.path, "model": m, "effort": r["reasoning_effort"], "n": len(r["messages"]), "q": q, "system": r["messages"][0]["content"]}) + "\n")
        if self.headers.get("Authorization", "").startswith("Bearer wrong"): return self.fail(400, "INVALID_ARGUMENT", "API key not valid. Please pass a valid API key.")
        first = m == "gemini-3.8-flash"
        if "allbusy" in q or ("busy" in q and first): return self.fail(503, "UNAVAILABLE", "This model is currently experiencing high demand.")
        if "daily" in q and first: return self.fail(429, "RESOURCE_EXHAUSTED", "You exceeded your current quota", "GenerateRequestsPerDayPerProjectPerModel-FreeTier")
        if "gone" in q and first: return self.fail(404, "NOT_FOUND", "no such model")
        if "silent" in q and first: time.sleep(40); return
        self.send_response(200); self.send_header("Content-Type", "text/event-stream"); self.send_header("Transfer-Encoding", "chunked"); self.end_headers()
        def raw_out(b): self.wfile.write(b"%x\r\n" % len(b) + b + b"\r\n"); self.wfile.flush()
        def say(d, fin=None):
            c = {"delta": {"role": "assistant", **({"content": d} if d else {})}, "index": 0}
            if fin: c["finish_reason"] = fin
            b = ("data: " + json.dumps({"choices": [c], "model": m}, ensure_ascii=random.random() < .5) + "\n\n").encode()
            k = random.randrange(1, len(b)); raw_out(b[:k]); raw_out(b[k:])      # cut anywhere, inside a letter too
        try:
            if "refuse" in q: say("", "content_filter: SAFETY")
            elif "nothing" in q and first: say("", "stop")
            else:
                t = answer(q) if "slow" not in q else "word " * 400
                pause = .05 if "slow" in q else .5 if "pause" in q else .004
                if "pause" in q: time.sleep(2.5)
                i = 0
                while i < len(t):
                    n = random.randrange(8, 40); say(t[i:i + n]); i += n; time.sleep(pause)
                    if "drop" in q and i > 30: self.wfile.flush(); self.connection.close(); return
                say("", "length" if "endless" in q else "stop")
            raw_out(b"data: [DONE]\n\n"); self.wfile.write(b"0\r\n\r\n"); self.wfile.flush()
        except OSError: pass

ThreadingHTTPServer.daemon_threads = True
ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), H).serve_forever()
