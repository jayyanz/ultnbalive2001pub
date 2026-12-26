/* The install itself, without a window (also run by /silent and the tests). */
#pragma once
#include <atomic>
#include <functional>
#include <string>
#include <vector>
#include "disc.h"

struct Known { uint64_t size; const char *sha256; const wchar_t *label; };      /* sha256 "" = not checked */
struct Extra { const wchar_t *label, *file, *dest; bool required; Known known; };

enum class Mode { New, Repair, Update };
enum Exit { kDone = 0, kBadArguments = 1, kWrongDisc = 2, kExtraRefused = 3, kBadFolder = 4, kCopyFailed = 5, kNoSpace = 6, kMusicFailed = 7, kCancelled = 8 };

struct Options {
    std::wstring source, dest;
    std::vector<std::wstring> extras;      /* by position in game::kExtras */
    std::wstring source2;                  /* ULT_SECOND_SOURCE (game.h): a second disc the game converts from; may be empty */
    Mode mode = Mode::New;
    bool music = true;
};
struct Context {
    Options o;
    std::function<void(const std::wstring &)> log = [](const std::wstring &) {};
    std::function<void(double)> progress = [](double) {};
    std::atomic<bool> cancel{ false };
};

/* what a folder is */
enum class Target { Free, Installed, Other, Protected, Invalid };
Target folder_state(const std::wstring &dir);
/* the folder an install really goes to: the one chosen, or a game folder inside it when it holds other files */
std::wstring resolve_dest(const std::wstring &chosen);
/* the game's root on a source (ending in a backslash or empty); false if the game is not there */
bool find_game(Disc &d, std::wstring &root);
int run_install(Context &c);
std::wstring app_version();
