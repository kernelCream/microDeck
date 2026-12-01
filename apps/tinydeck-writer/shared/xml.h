// A small streaming XML reader (fed in pieces, as a zip entry inflates) and the escaping for writing.
#pragma once
#include <string>
#include <vector>
#include <stdio.h>

struct XmlAttr { std::string k, v; };
struct XmlSink {
    virtual ~XmlSink() {}
    virtual void start(const std::string &name, const std::vector<XmlAttr> &a) = 0;
    virtual void end(const std::string &name) = 0;
    virtual void text(const std::string &utf8) = 0;
};
const char *xml_attr(const std::vector<XmlAttr> &a, const char *k);   // nullptr if absent

class XmlReader {
  public:
    explicit XmlReader(XmlSink *s) : sink(s) {}
    void feed(const char *p, size_t n);
    void finish();
  private:
    XmlSink *sink;
    int state = 0;          // 0 text, 1 tag, 2 comment, 3 cdata, 4 pi/doctype
    std::string buf;
    char quote = 0;
    void flush_text();
    void tag();
};
// writing: text as UTF-8 from Windows-1252, with & < > " escaped
void xml_esc(std::string &o, const std::string &cp1252);
void xml_esc_utf8(std::string &o, const std::string &utf8);
