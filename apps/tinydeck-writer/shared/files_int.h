// What the file formats share: a zip writer (stored entries), reading zip entries into the XML
// reader, lengths, font names, and a builder that turns what a reader finds into paragraphs.
#pragma once
#include "doc.h"
#include "xml.h"
#include "wr.h"
#include <stdio.h>
#include <string>
#include <vector>
#include <map>

// ---------------------------------------------------------------- a zip file, entries stored as they are
struct ZipW {
    FILE *f = nullptr;
    bool ok = true;
    struct E { std::string name; uint32_t crc = 0, size = 0, off = 0; };
    std::vector<E> ents;
    std::string pend;
    bool open(const std::string &path);
    void begin(const char *name);
    void put(const std::string &s) { pend += s; if (pend.size() > 3072) flush(); }
    void put(const char *s) { pend += s; if (pend.size() > 3072) flush(); }
    void flush();
    void end();
    bool close();
};
// one entry of a zip file through the XML reader; false if it is not there
bool zip_parse(const std::string &path, const char *entry, XmlSink *sink, std::string *err);
bool zip_has(const std::string &path, const char *entry);

// ---------------------------------------------------------------- units and names
int parse_len(const char *s);                  // "2cm" "0.5in" "12pt" "10mm" -> twips
std::string cm(int twips);                     // "2.001cm"
std::string pt(int half_points);               // "12pt"
int fam_of_name(const std::string &name);      // a font name -> FAM_SERIF / SANS / MONO
uint32_t parse_color(const char *s);           // "#rrggbb" or "rrggbb"
std::string hex6(uint32_t c);                  // "rrggbb"
void overlay(CharAttr &a, const CharAttr &b);  // b's set parts onto a
void overlay(ParaAttr &a, const ParaAttr &b);

// ---------------------------------------------------------------- building a document while reading
struct Builder {
    std::vector<Para> out;
    std::vector<Table> tables;
    bool in_p = false;
    Para p;
    // tables
    int tdepth = 0;
    std::vector<std::vector<Para>> rows;
    std::vector<int> colw;
    bool in_cell = false, cell_has_p = false;
    Para cell;
    uint16_t next_id = 1;

    void para_begin(int style, const ParaAttr &pa, uint16_t mark_attr);
    void text(const std::string &cp, uint16_t attr);
    void para_end();
    void page_break_next();                    // the next paragraph starts a page (a break inside a run)
    bool pending_break = false;
    Para &target() { return in_cell ? cell : p; }
    bool in_para() const { return in_p || (in_cell && cell_has_p); }
    void table_begin();
    void column(int w, int repeat = 1);
    void row_begin();
    void cell_begin();
    void cell_end();
    void row_end();
    void table_end();
    void finish(Doc &d);
};
