#include <game.h>
/* nothing after the copy: no registry (the core answers the game's keys), no DirectX, no 3DSetup, no shortcuts */
bool game::after_copy(Context &, std::wstring &) { return true; }
