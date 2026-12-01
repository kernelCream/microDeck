#include "xml.h"
#include "wr.h"
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

const char *xml_attr(const std::vector<XmlAttr> &a, const char *k)
{
    for (auto &x : a) if (x.k == k) return x.v.c_str();
    return nullptr;
}

static void put_utf8(std::string &o, uint32_t u)
{
    if (u < 0x80) o += (char)u;
    else if (u < 0x800) { o += (char)(0xC0 | u >> 6); o += (char)(0x80 | (u & 63)); }
    else if (u < 0x10000) { o += (char)(0xE0 | u >> 12); o += (char)(0x80 | ((u >> 6) & 63)); o += (char)(0x80 | (u & 63)); }
    else { o += (char)(0xF0 | u >> 18); o += (char)(0x80 | ((u >> 12) & 63)); o += (char)(0x80 | ((u >> 6) & 63)); o += (char)(0x80 | (u & 63)); }
}
static std::string decode(const char *s, size_t n)
{
    std::string o;
    o.reserve(n);
    for (size_t i = 0; i < n; i++) {
        if (s[i] != '&') { o += s[i]; continue; }
        size_t e = i + 1;
        while (e < n && e < i + 12 && s[e] != ';') e++;
        if (e >= n || s[e] != ';') { o += '&'; continue; }
        std::string ent(s + i + 1, e - i - 1);
        if (ent == "lt") o += '<';
        else if (ent == "gt") o += '>';
        else if (ent == "amp") o += '&';
        else if (ent == "quot") o += '"';
        else if (ent == "apos") o += '\'';
        else if (!ent.empty() && ent[0] == '#') {
            uint32_t u = ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X') ? (uint32_t)strtoul(ent.c_str() + 2, nullptr, 16) : (uint32_t)strtoul(ent.c_str() + 1, nullptr, 10);
            put_utf8(o, u);
        } else { o += '&'; continue; }
        i = e;
    }
    return o;
}

void XmlReader::flush_text()
{
    if (buf.empty()) return;
    sink->text(decode(buf.data(), buf.size()));
    buf.clear();
}
void XmlReader::tag()
{
    // buf holds what was between < and >
    const char *s = buf.c_str();
    size_t n = buf.size();
    if (!n) return;
    bool closing = s[0] == '/';
    bool empty = n > 0 && s[n - 1] == '/';
    size_t i = closing ? 1 : 0, e = empty ? n - 1 : n;
    size_t ns = i;
    while (i < e && !isspace((unsigned char)s[i])) i++;
    std::string name(s + ns, i - ns);
    if (closing) { sink->end(name); return; }
    std::vector<XmlAttr> a;
    while (i < e) {
        while (i < e && isspace((unsigned char)s[i])) i++;
        size_t ks = i;
        while (i < e && s[i] != '=' && !isspace((unsigned char)s[i])) i++;
        if (i == ks) break;
        std::string k(s + ks, i - ks);
        while (i < e && s[i] != '=') i++;
        i++;
        while (i < e && isspace((unsigned char)s[i])) i++;
        if (i >= e) break;
        char q = s[i];
        if (q != '"' && q != '\'') break;
        size_t vs = ++i;
        while (i < e && s[i] != q) i++;
        a.push_back({k, decode(s + vs, i - vs)});
        i++;
    }
    sink->start(name, a);
    if (empty) sink->end(name);
}
void XmlReader::feed(const char *p, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        char c = p[i];
        switch (state) {
            case 0:
                if (c == '<') { flush_text(); state = 1; quote = 0; }
                else {
                    buf += c;
                    if (buf.size() > 16384 && c == ' ') flush_text();
                }
                break;
            case 1:
                if (quote) { buf += c; if (c == quote) quote = 0; break; }
                if (c == '"' || c == '\'') { quote = c; buf += c; break; }
                if (c == '>') {
                    if (!buf.empty() && (buf[0] == '?' || buf[0] == '!')) { buf.clear(); state = 0; break; }
                    tag();
                    buf.clear();
                    state = 0;
                    break;
                }
                buf += c;
                if (buf.size() == 3 && buf == "!--") { state = 2; buf.clear(); }
                else if (buf.size() == 8 && buf == "![CDATA[") { state = 3; buf.clear(); }
                break;
            case 2:   // comment: until -->
                buf += c;
                if (buf.size() > 3) buf.erase(0, buf.size() - 3);
                if (buf == "-->") { buf.clear(); state = 0; }
                break;
            case 3:   // CDATA: the text as it is
                buf += c;
                if (buf.size() >= 3 && !buf.compare(buf.size() - 3, 3, "]]>")) {
                    buf.resize(buf.size() - 3);
                    sink->text(buf);
                    buf.clear();
                    state = 0;
                }
                break;
        }
    }
}
void XmlReader::finish() { if (state == 0) flush_text(); buf.clear(); }

void xml_esc(std::string &o, const std::string &s)
{
    for (uint8_t c : s) {
        switch (c) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            default:
                if (c < 0x20 && c != '\t' && c != '\n') break;
                cp_to_utf8(c, o);
        }
    }
}
void xml_esc_utf8(std::string &o, const std::string &s)
{
    for (char c : s) {
        switch (c) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            default: o += c;
        }
    }
}
