/* The ult kit: small parts every game uses the same way. Kept in jayyanz/ulttemplate; each game has a copy.
   DO NOT EDIT IN A GAME'S REPOSITORY. Change it in the template, raise src/kit/VERSION, then run
   tools/ult/kit_update.sh in the game. CC0 1.0. Windows 10 and 11, C++17, no libraries beyond Windows' own.

   Never put it in a DLL that must also load on Windows 98 (ultnfs2se's glide2x.dll): keep it in the ones only newer
   Windows loads.

   Call order, from our DLL before any game code runs (not inside DllMain, apart from shift_held):
     settings_move (if the settings file was renamed), settings_open, log_open, log_system, backup_saves, then guard_start once the game is starting. */
#pragma once
#include <windows.h>
#include <string>
#include <vector>

namespace kit {

/* ---- settings.cpp ---- */
/* Shift held down: read once, as early as possible. DllMain is fine for this one. */
bool shift_held();
struct Value { const char *section, *key, *value; };
/* A settings file that got a new name. Once only, when <dir>\<name>.ini is not there yet: it is made from the default, and
   the settings the player changed are carried over. One still at `old_default` is not, so it gets today's default. The old
   file is left alone. True if anything was moved or there was nothing to do. */
struct Moved { const char *old_section, *old_key, *old_default, *section, *key; };
bool settings_move(const std::wstring &dir, const std::wstring &name, const std::wstring &old_file, const std::vector<Moved> &list);
/* Opens <dir>\<name>.ini. Made from <name>.ini.default if missing; settings new in the default are added to the
   player's file with their comments, and nothing already there changes. With safe = true the values in `safe_values`
   are used instead of the file's, for this run only: the file is not changed. False = the file could not be written
   (reading still works). ANSI or UTF-8 files. Saved whole or not at all: never half a file, and a file that is only
   out of reach for a moment (a network share, held open) is never replaced by a fresh one. */
bool settings_open(const std::wstring &dir, const std::wstring &name, bool safe, const std::vector<Value> &safe_values);
std::string get(const char *section, const char *key, const char *otherwise);
int get_int(const char *section, const char *key, int otherwise);
/* From the options menu. In a safe start the new value is also used straight away. */
bool set(const char *section, const char *key, const char *value);
bool safe_start();

/* ---- log.cpp ---- */
/* Takes the PC name, user name, server names and folder paths out of a line. "P:\Sam\Games\X\a.dll" becomes
   "<game>\a.dll" inside the game folder and "<path>\a.dll" elsewhere. Put paths in "quotes" in log lines, so that
   names with spaces are taken out whole. */
std::string redact(const std::string &line, const std::wstring &game_dir);
/* <dir>\logs\<name>.log, started again each run; the last one is kept as <name>.old.log. The first line has the time and
   version. Public logs hold no names or paths. With ult-test.txt in the game folder (our test packages put it there, public
   ones never do) the log keeps them and is stamped with the PC name. */
bool log_open(const std::wstring &dir, const std::wstring &name, const char *version);
bool log_test_pc();                                             /* ult-test.txt was found */
/* Windows version, graphics cards and their driver versions. On a test PC also the processor, memory and screens.
   Not from DllMain. */
void log_system();
void log(const char *format, ...) __attribute__((format(gnu_printf, 1, 2)));

/* ---- saves.cpp ---- */
/* Before an update touches anything: copies the player's files to <dir>\backup\<date> before <version>\.
   `files` are names, or whole folders ending in a backslash; a name may have * in it. Does nothing when <version> was
   already backed up for. Backups are never deleted. False = a file could not be copied (err says which): stop the update. */
bool backup_saves(const std::wstring &dir, const std::wstring &version, const std::vector<std::wstring> &files, std::wstring &err);

/* ---- guard.cpp ---- */
/* One thread of ours that watches whether the game is in front. While it is: the screen stays awake and the Windows key
   is blocked. front_changed (may be null) is called on that thread when the game goes to the back (false) and returns
   (true): set a flag there and pause or mute from the game's own thread. */
struct Guard { bool keep_awake = true, block_windows_key = true; void (*front_changed)(bool front) = nullptr; };
bool guard_start(const Guard &g);
void guard_set(bool keep_awake, bool block_windows_key);        /* from the options menu */
void guard_stop();                                              /* not from DllMain. Not needed when the process ends */
bool in_front();

/* ---- overlay.cpp ---- */
/* True once each time the key goes down while the game is in front. Call every frame, one Key for each hotkey. */
struct Key { int vk; bool ctrl = false; bool was = false; bool pressed(); };
/* Call tick() at every present. text() is "60 fps  16.7 ms  worst 18.1", worked out twice a second. */
class FrameRate {
public:
    void tick();
    void add(double ms);                                        /* tick() with the time given, for tests */
    const char *text() const { return text_; }
private:
    LARGE_INTEGER last_ = {};
    double sum_ = 0, worst_ = 0;
    int n_ = 0;
    char text_[64] = "";
};
/* Text as a picture to draw over the game: white with a dark edge, RGBA, premultiplied alpha, top row first. */
struct Picture { int w = 0, h = 0; std::vector<unsigned char> rgba; };
Picture text_picture(const char *text, int height);
/* Saves <dir>\screenshots\<name>_YYYY-MM-DD_HH-MM-SS-mmm.png on another thread. Rows top first, `pitch` bytes apart;
   bgra = blue first. Alpha is ignored. The pixels are copied before it returns. */
bool screenshot(const std::wstring &dir, const std::wstring &name, const void *pixels, int w, int h, int pitch, bool bgra);
}
