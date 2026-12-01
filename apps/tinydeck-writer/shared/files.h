// Files: OpenDocument Text (.odt, Writer's own), Word (.docx), plain text (.txt), and out only:
// HTML (.html) and PDF (.pdf, laid out as the pages are, in the standard PDF fonts that match the
// Liberation ones).
#pragma once
#include "doc.h"
#include <string>

namespace files {
enum Fmt { F_ODT, F_DOCX, F_TXT, F_HTML, F_PDF, F_UNKNOWN };
Fmt fmt_of(const std::string &path);
const char *ext_of(Fmt f);
bool load(Doc &d, const std::string &path, std::string *err);
bool save(Doc &d, const std::string &path, Fmt f, std::string *err);
// progress while saving or opening big files (0..100), may be null
extern void (*progress)(int pct);
}

// the parts (files_*.cpp)
bool odt_load(Doc &d, const std::string &path, std::string *err);
bool odt_save(const Doc &d, const std::string &path, std::string *err);
bool docx_load(Doc &d, const std::string &path, std::string *err);
bool docx_save(const Doc &d, const std::string &path, std::string *err);
bool pdf_save(Doc &d, const std::string &path, std::string *err);
