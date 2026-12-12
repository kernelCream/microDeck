// MicroKnowledge: the library on the SD card (portable: the Cardputer and the PC tests use it).
//
//   /wiki/simple/            the encyclopedia: TinyDeck Wiki's pack (tools/mkwiki.py in tinydeck-wiki)
//   /notes/                  notes: plain text with Markdown, one file each, folders one level deep
//                            (the same folder TinyDeck Notes uses)
//   /knowledge/reference/<Shelf>/<Guide>.md     the reference library
//   /knowledge/learn/<Course>/course.txt + *.md  courses (lessons in file-name order; cards.txt: its cards)
//   /knowledge/cards/<Deck>.txt                 flash card decks (front<Tab>back, front :: back, Q:/A:)
//   /knowledge/state.txt     favourites, history, reading places, lessons done, the study day
//   /knowledge/srs.txt       each card's schedule
//
// Everything is found by a key: w:<article id>, r:<guide path>, l:<course>/<lesson file>, n:<note path>,
// d:<deck path>.
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

namespace lib {

struct Section { std::string title; uint32_t off; int level; };
struct Entry { std::string key, title; };

void init(const char *root);              // "/sd"
std::string path(const char *rel);        // root + rel
bool read_file(const std::string &p, std::string &out, size_t max = 1 << 20);
bool write_file(const std::string &p, const std::string &data);   // beside, then swapped in

// ---------------------------------------------------------------- text
std::string fold(const std::string &s);   // lower case, accents off: for matching
// how well `text` matches the words of a folded query (0: not at all)
int match(const std::string &folded_query, const std::string &text);
void sections_of(const std::string &md, std::vector<Section> &out);   // its # headings, outside code
std::string title_of(const std::string &md, const std::string &fallback);   // the first # heading or line
std::string plain(const std::string &md, size_t max);   // a line of the text, its Markdown marks off
std::string file_title(const std::string &name);       // "03 Ohm's law.md" -> "Ohm's law"
std::string thousands(long n);                          // 286133 -> "286,133"

// ---------------------------------------------------------------- state
void load_state();
void save_state();
bool is_fav(const std::string &key);
void toggle_fav(const std::string &key, const std::string &title);
const std::vector<Entry> &favs();
void visited(const std::string &key, const std::string &title);   // history, and "continue"
const std::vector<Entry> &history();
uint32_t place(const std::string &key);   // where you stopped reading (a byte of its document)
void set_place(const std::string &key, uint32_t off);
void forget(const std::string &key);      // gone (a note deleted)
int today();                              // the study day (real days when the clock is set)
void tick_day(uint32_t unix_now);         // keeps it: real days, or a new day after a power cut

// ---------------------------------------------------------------- the encyclopedia
bool wiki_ok();
std::string wiki_name();
int wiki_count();
struct WikiDoc {
    std::string title, desc, md;
    std::vector<int> targets;             // [text](n): article targets[n]
    std::vector<Section> secs;
    std::vector<int> cats;
    bool cut = false;
};
bool wiki_doc(int id, WikiDoc &d, bool lead_only);
std::string wiki_title(int id);
std::string wiki_desc(int id);
int wiki_find(const std::string &title);   // an article by its title (or another name), -1 none
struct Hit { int id; std::string title, detail; };
void wiki_search(const std::string &q, int max, std::vector<Hit> &out);
struct Topic { int id; std::string name; int n_art, n_sub; };
bool wiki_topic(int id, std::string &name, std::vector<Topic> &subs, std::vector<Hit> &arts, int max_arts);
int wiki_random();

// ---------------------------------------------------------------- the reference library
struct Guide { std::string path, title, shelf; std::vector<Section> secs; size_t size; };
struct Shelf { std::string name; std::vector<int> guides; };
void ref_scan();                          // reads the headings of every guide (once)
const std::vector<Guide> &guides();
const std::vector<Shelf> &shelves();
int guide_of(const std::string &path);
struct RefHit { int guide; int sec; int score; };   // sec -1: the guide itself
void ref_search(const std::string &q, int max, std::vector<RefHit> &out);

// ---------------------------------------------------------------- courses
struct Lesson { std::string file, title; bool done; };
struct Course { std::string dir, name, subject, about, level; std::vector<Lesson> lessons; int done = 0; bool cards = false; };
void learn_scan();
std::vector<Course> &courses();
int course_of(const std::string &dir);
void set_done(int course, int lesson, bool done);
int learn_percent();                      // all courses: lessons done

// ---------------------------------------------------------------- notes
struct Note { std::string path, title; uint32_t mtime = 0; long size = 0; bool folder = false; int count = 0; };
void notes_list(const std::string &folder, std::vector<Note> &out);   // folders first, then the latest
void notes_all(std::vector<Note> &out);                                // every note, every folder
bool note_load(const std::string &path, std::string &text);
bool note_save(const std::string &path, const std::string &text);
bool note_delete(const std::string &path);
bool note_move(const std::string &path, const std::string &folder, std::string &new_path);
std::string note_new_path(const std::string &folder, uint32_t local_now);
bool folder_new(const std::string &name);
std::string note_title(const std::string &text);
void notes_search(const std::string &q, int max, std::vector<Note> &out);   // titles, then the text
int notes_count(int *folders);

// ---------------------------------------------------------------- flash cards
struct Card { std::string front, back; uint32_t id; };
struct Deck { std::string path, name; int total = 0, due = 0, fresh = 0; bool course = false; };
void decks_scan(std::vector<Deck> &out);   // /knowledge/cards, and the courses' cards
bool deck_load(const std::string &path, std::vector<Card> &out, std::string *name = nullptr);
void cards_parse(const std::string &text, const std::string &deck_key, std::vector<Card> &out, std::string *name);
bool deck_add(const std::string &path, const std::string &front, const std::string &back);
bool deck_new(const std::string &name, std::string &path);
struct Srs { uint16_t reps, ivl, ease, lapses; int32_t due; };   // ivl in days, ease in %
bool srs_get(uint32_t id, Srs *out);
bool srs_due(uint32_t id);                // known and due today
void srs_answer(uint32_t id, int grade);  // 1 again, 2 hard, 3 good, 4 easy
int srs_next_ivl(uint32_t id, int grade); // the days it would wait
void srs_save();
int cards_due_total(int *decks);

}  // namespace lib
