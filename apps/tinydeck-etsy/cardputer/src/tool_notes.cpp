// Notes: plain .txt files in /notes on the SD card, with a small word-wrapping editor.
#include <SD.h>
#include <algorithm>
#include <vector>
#include "store.h"
#include "text.h"
#include "tool.h"

namespace tools {
using namespace ui;

static const char* DIR = "/notes";
static const int MAX_LEN = 16000;
static const int LINE_H = 13;
static const int TEXT_Y = HEADER_H + 2;
static const int VIS_LINES = (H - TEXT_Y) / LINE_H;  // 9
static const int TEXT_X = 4;
static const int TEXT_W = W - TEXT_X - 5;

struct NoteInfo {
    String path, title;
    size_t size;
    time_t mtime;
};

enum NoteMode { N_LIST, N_EDIT, N_CONFIRM };
static NoteMode mode = N_LIST;
static std::vector<NoteInfo> notes;
static int nSel = 0, nTop = 0;

static String path, text;
static int cur = 0, top = 0;
static bool dirty = false;
static std::vector<int> starts;  // first byte of each wrapped line
static uint8_t cw[128];          // cached ASCII glyph widths
static bool cwReady = false;

// ---------- files ----------

static String titleOf(const String& body) {
    String t = body;
    int nl = t.indexOf('\n');
    if (nl >= 0) t = t.substring(0, nl);
    t.trim();
    return t.length() ? t : String("(empty)");
}

static void loadList() {
    notes.clear();
    if (!store::hasSd()) return;
    if (!SD.exists(DIR)) SD.mkdir(DIR);
    File d = SD.open(DIR);
    if (!d) return;
    for (File f = d.openNextFile(); f; f = d.openNextFile()) {
        String name = f.name();
        if (!f.isDirectory() && name.endsWith(".txt")) {
            NoteInfo n;
            n.path = String(DIR) + "/" + name.substring(name.lastIndexOf('/') + 1);
            n.size = f.size();
            n.mtime = f.getLastWrite();
            char buf[64];
            int k = f.read((uint8_t*)buf, sizeof buf - 1);
            buf[max(0, k)] = 0;
            n.title = titleOf(buf);
            notes.push_back(n);
        }
        f.close();
    }
    d.close();
    std::sort(notes.begin(), notes.end(), [](const NoteInfo& a, const NoteInfo& b) { return a.mtime > b.mtime; });
    nSel = constrain(nSel, 0, max(0, (int)notes.size() - 1));
}

static bool loadNote(const String& p) {
    File f = SD.open(p, FILE_READ);
    if (!f) return false;
    text = "";
    text.reserve(min((size_t)MAX_LEN, f.size()) + 16);
    char buf[256];
    while (f.available() && (int)text.length() < MAX_LEN) {
        int n = f.read((uint8_t*)buf, sizeof buf - 1);
        if (n <= 0) break;
        buf[n] = 0;
        for (int i = 0; i < n; i++)
            if (buf[i] == '\r' || buf[i] == 0) buf[i] = buf[i] == 0 ? ' ' : '\r';
        String chunk = buf;
        chunk.replace("\r", "");
        text += chunk;
    }
    f.close();
    return true;
}

static void saveNote() {
    if (!dirty) return;
    dirty = false;
    String body = text;
    body.trim();
    if (!body.length()) {  // an empty note is deleted
        if (SD.exists(path)) SD.remove(path);
        return;
    }
    String tmp = path + ".tmp";
    File f = SD.open(tmp, FILE_WRITE);
    if (!f) {
        flash("Couldn't save note", RED);
        return;
    }
    bool ok = f.print(text) == text.length();
    f.close();
    if (ok) {
        if (SD.exists(path)) SD.remove(path);
        ok = SD.rename(tmp, path);
    }
    flash(ok ? "Saved" : "Couldn't save note", ok ? GREEN : RED, 900);
}

static String newPath() {
    char name[40];
    if (timeIsSet()) {
        time_t t = time(nullptr);
        struct tm tm;
        localtime_r(&t, &tm);
        strftime(name, sizeof name, "/notes/%Y%m%d-%H%M%S.txt", &tm);
        if (!SD.exists(name)) return name;
    }
    for (int i = 1;; i++) {
        snprintf(name, sizeof name, "/notes/note-%03d.txt", i);
        if (!SD.exists(name)) return name;
    }
}

// ---------- layout ----------

static int charW(uint8_t ch) {
    if (ch < 128) return cw[ch];
    if ((ch & 0xC0) == 0x80) return 0;  // UTF-8 continuation
    return 12;                          // full-width glyph
}

static int widthOf(int from, int to) {
    int w = 0;
    for (int i = from; i < to; i++) w += charW(text[i]);
    return w;
}

static void layout() {
    starts.clear();
    starts.push_back(0);
    int lineStart = 0, w = 0, lastSpace = -1;
    int n = text.length();
    for (int i = 0; i < n; i++) {
        uint8_t ch = text[i];
        if (ch == '\n') {
            starts.push_back(i + 1);
            lineStart = i + 1;
            w = 0;
            lastSpace = -1;
            continue;
        }
        int c = charW(ch);
        if (w + c > TEXT_W && i > lineStart && c > 0) {
            int brk = lastSpace >= lineStart ? lastSpace + 1 : i;
            starts.push_back(brk);
            lineStart = brk;
            w = widthOf(brk, i);
            lastSpace = -1;
        }
        if (ch == ' ') lastSpace = i;
        w += c;
    }
}

static int lineEnd(int l) {  // end of line l's visible text
    int e = l + 1 < (int)starts.size() ? starts[l + 1] : text.length();
    if (e > starts[l] && e <= (int)text.length() && e - 1 >= 0 && text[e - 1] == '\n') e--;
    return e;
}

static int lineOf(int pos) {
    int l = std::upper_bound(starts.begin(), starts.end(), pos) - starts.begin() - 1;
    return max(0, l);
}

static int posAtX(int l, int x) {
    int p = starts[l], e = lineEnd(l), w = 0;
    while (p < e) {
        int c = charW(text[p]);
        if (w + c / 2 >= x) break;
        w += c;
        p++;
        while (p < e && (text[p] & 0xC0) == 0x80) p++;
    }
    return p;
}

// ---------- editing ----------

static void openNote(const String& p, bool fresh) {
    path = p;
    text = "";
    if (!fresh && !loadNote(p)) {
        flash("Couldn't open note", RED);
        return;
    }
    cur = fresh ? 0 : text.length();
    top = 0;
    dirty = false;
    mode = N_EDIT;
}

static void closeNote() {
    saveNote();
    text = "";
    text = String();  // give the memory back
    mode = N_LIST;
    loadList();
}

static void insert(const String& s) {
    if ((int)(text.length() + s.length()) > MAX_LEN) {
        flash("Note is full", AMBER, 1000);
        return;
    }
    text = text.substring(0, cur) + s + text.substring(cur);
    cur += s.length();
    dirty = true;
}

static void eraseBefore() {
    if (cur <= 0) return;
    int p = cur - 1;
    while (p > 0 && (text[p] & 0xC0) == 0x80) p--;
    text.remove(p, cur - p);
    cur = p;
    dirty = true;
}

static void eraseAfter() {
    if (cur >= (int)text.length()) return;
    int p = cur + 1;
    while (p < (int)text.length() && (text[p] & 0xC0) == 0x80) p++;
    text.remove(cur, p - cur);
    dirty = true;
}

static bool editKey(const KeyEv& e) {
    layout();
    int l = lineOf(cur);
    if (e.ctrl && lower(e) == 's') {  // ctrl+s saves without closing
        dirty = true;
        saveNote();
    } else if (e.esc) closeNote();
    else if (e.enter) insert("\n");
    else if (e.bksp) eraseBefore();
    else if (e.del) eraseAfter();
    else if (e.left) {
        if (cur > 0) cur--;
        while (cur > 0 && (text[cur] & 0xC0) == 0x80) cur--;
    } else if (e.right) {
        if (cur < (int)text.length()) cur++;
        while (cur < (int)text.length() && (text[cur] & 0xC0) == 0x80) cur++;
    } else if (e.up || e.down) {
        int x = widthOf(starts[l], cur);
        int nl = l + (e.up ? -1 : 1);
        if (nl < 0) cur = 0;
        else if (nl >= (int)starts.size()) cur = text.length();
        else cur = posAtX(nl, x);
    } else if (char c = typed(e)) {
        char s[2] = {c, 0};
        insert(s);
    }
    return true;
}

// ---------- tool ----------

static void notesEnter() {
    if (!store::hasSd()) store::begin();
    if (!cwReady) {
        M5Canvas& c = gfx();
        c.setFont(UI_F_BODY);
        for (int i = 0; i < 128; i++) {
            char s[2] = {(char)(i < 32 ? ' ' : i), 0};
            cw[i] = c.textWidth(s);
        }
        cwReady = true;
    }
    mode = N_LIST;
    loadList();
}

static void notesLeave() {
    if (mode == N_EDIT) closeNote();
    mode = N_LIST;
    notes.clear();
}

static bool notesKey(const KeyEv& e) {
    if (!store::hasSd()) return !isBack(e);
    if (mode == N_EDIT) return editKey(e);
    if (mode == N_CONFIRM) {
        if (lower(e) == 'y' && nSel < (int)notes.size()) {
            SD.remove(notes[nSel].path);
            loadList();
            flash("Deleted", TEXT, 900);
        }
        mode = N_LIST;
        return true;
    }
    int n = notes.size();
    char k = lower(e);
    if (isBack(e)) return false;
    if (isUp(e) && nSel > 0) nSel--;
    else if (isDown(e) && nSel + 1 < n) nSel++;
    else if (k == 'n') openNote(newPath(), true);
    else if (e.enter && n) openNote(notes[nSel].path, false);
    else if (k == 'd' && n) mode = N_CONFIRM;
    return true;
}

static void drawList(M5Canvas& c) {
    header(c, "Notes", AMBER, String(notes.size()) + (notes.size() == 1 ? " note" : " notes"));
    if (notes.empty()) {
        drawCentered("No notes yet", 52, UI_F_BOLD, DIM);
        drawCentered("Press N to write one", 70, UI_F_SMALL, FAINT);
        return;
    }
    const int rowH = 24, rows = (H - HEADER_H - 12) / rowH;
    if (nSel < nTop) nTop = nSel;
    if (nSel >= nTop + rows) nTop = nSel - rows + 1;
    for (int r = 0; r < rows && nTop + r < (int)notes.size(); r++) {
        const NoteInfo& n = notes[nTop + r];
        int y = HEADER_H + 1 + r * rowH;
        bool s = nTop + r == nSel;
        if (s) {
            c.fillRect(0, y, W, rowH - 1, SELBG);
            c.fillRect(0, y, 3, rowH - 1, AMBER);
        }
        c.setFont(UI_F_BOLD);
        c.setTextColor(TEXT);
        c.drawString(fit(n.title, W - 14), 7, y + 1);
        c.setFont(UI_F_SMALL);
        c.setTextColor(DIM);
        String meta = (n.mtime > 1600000000 ? fmtDateTime(n.mtime) + "  " : String("")) + String(n.size) + " bytes";
        c.drawString(meta, 7, y + 13);
    }
    drawScrollbar(HEADER_H + 1, rows * rowH, notes.size(), rows, nTop);
    footer(c, "Enter open   N new   D delete   Esc back");
}

static void drawEdit(M5Canvas& c) {
    layout();
    int l = lineOf(cur);
    if (l < top) top = l;
    if (l >= top + VIS_LINES) top = l - VIS_LINES + 1;
    String name = path.substring(path.lastIndexOf('/') + 1);
    header(c, String(dirty ? "* " : "") + name, AMBER, String(l + 1) + "/" + String(starts.size()) + "  Esc save");
    c.setFont(UI_F_BODY);
    c.setTextColor(TEXT);
    for (int i = 0; i < VIS_LINES && top + i < (int)starts.size(); i++) {
        int li = top + i;
        c.drawString(text.substring(starts[li], lineEnd(li)), TEXT_X, TEXT_Y + i * LINE_H);
    }
    if ((millis() / 500) % 2 == 0) {
        int x = TEXT_X + widthOf(starts[l], cur);
        c.fillRect(x, TEXT_Y + (l - top) * LINE_H, 2, LINE_H - 1, AMBER);
    }
    drawScrollbar(TEXT_Y, VIS_LINES * LINE_H, starts.size(), VIS_LINES, top);
}

static void notesDraw(M5Canvas& c) {
    c.fillScreen(BG);
    if (!store::hasSd()) {
        header(c, "Notes", AMBER);
        drawCentered("Insert a microSD card", 52, UI_F_BOLD, TEXT);
        drawCentered("Notes are saved in /notes as .txt", 72, UI_F_SMALL, DIM);
        return;
    }
    if (mode == N_EDIT) return drawEdit(c);
    drawList(c);
    if (mode == N_CONFIRM && nSel < (int)notes.size()) {
        c.fillRoundRect(16, 40, W - 32, 52, 6, PANEL);
        c.drawRoundRect(16, 40, W - 32, 52, 6, RED);
        drawCentered("Delete this note?", 48, UI_F_BOLD, TEXT);
        drawCentered(notes[nSel].title, 63, UI_F_SMALL, DIM);
        drawCentered("Y delete    any other key: keep", 76, UI_F_SMALL, AMBER);
    }
}

static bool notesTick() {
    if (mode != N_EDIT) return false;
    static uint32_t last = 0;
    uint32_t phase = millis() / 500;
    if (phase != last) {
        last = phase;
        return true;
    }
    return false;
}

const Tool NOTES = {"Notes", rgb(255, 180, 40), notesEnter, notesLeave, notesKey, notesTick, notesDraw, nullptr};

}  // namespace tools
