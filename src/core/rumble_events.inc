/*
 * The six in-match events that rumble on the PS2 version, found in the PC exe (Release 3). The engine raises every match event through one dispatcher, 0x48A3D0
 * (thiscall: the listener list, the event). An event is a small record: the address of its descriptor,
 * then its values. Each of the six has one emitter; the dispatcher call inside it is replaced by ours,
 * which starts the rumble for the event (pads_sdl.inc) and then calls the game's dispatcher as before.
 * Included by nba2001core.cpp, inside namespace nba2001::core. Addresses of the NLSC exe only.
 */
enum RumbleEvent { kEvDunk, kEvRimHang, kEvBlock, kEvPlayerHit, kEvPlayerHitHard, kEvPlayerHitGround, kRumbleEvents };

struct RumbleSite { uint32_t call; BYTE was[5]; uint32_t descriptor; const char *name; int players; };
static const RumbleSite kRumbleSites[kRumbleEvents] = {
    { 0x00683BFC, { 0xE8, 0xCF, 0x67, 0xE0, 0xFF }, 0x00758600, "dunk", 1 },
    { 0x00683CD6, { 0xE8, 0xF5, 0x66, 0xE0, 0xFF }, 0x00758610, "rim hang", 1 },
    { 0x00687453, { 0xE8, 0x78, 0x2F, 0xE0, 0xFF }, 0x0072FAE8, "block", 1 },
    { 0x006870E1, { 0xE8, 0xEA, 0x32, 0xE0, 0xFF }, 0x007588F0, "player hit", 2 },
    { 0x00686FE1, { 0xE8, 0xEA, 0x33, 0xE0, 0xFF }, 0x007588E0, "player hit hard", 2 },
    { 0x006871C6, { 0xE8, 0x05, 0x32, 0xE0, 0xFF }, 0x00758900, "player hit ground", 1 },
};

/* The ten players on court are fixed records of 0x728 bytes from 0x8B0BE8 (the game object at
   [0x8B90E4] holds their addresses from +0xF58). In a record: +0 the place on court (0 to 9), +4 a
   16-bit word, the input place of the user who has the player now (1, 2 the keyboards, 3 up the
   joysticks in the order they were listed) or -1 for the computer, +0x38 a pointer to the player's
   own data, whose first word is the id the events carry. */
constexpr uint32_t kCourtPlayers = 0x008B0BE8;
constexpr uint32_t kCourtPlayerSize = 0x728;
constexpr int kCourtPlayerCount = 10;
constexpr int kFirstJoystickPlace = 3;

/* the pad (0 to 3) of the user who has the player with this id now; -1: the computer, a keyboard, or no such player */
static int rumble_pad_of(uint32_t id, int *court)
{
    int i;
    *court = -1;
    for (i = 0; i < kCourtPlayerCount; i++) {
        const BYTE *p = (const BYTE *)(uintptr_t)(kCourtPlayers + i * kCourtPlayerSize);
        const uint32_t *own = *(const uint32_t *const *)(p + 0x38);
        if (own && *own == id) {
            int place = *(const int16_t *)(p + 4);
            *court = i;
            return place >= kFirstJoystickPlace && place < kFirstJoystickPlace + kPads ? place - kFirstJoystickPlace : -1;
        }
    }
    return -1;
}

/* One of the six events has been raised. The values: dunk (the dunker, a flag), rim hang (the player),
   block (the blocker), player hit and player hit hard (the player bumped, the player who ran into him,
   a signed value: above 0 when the runner was moving fast), player hit ground (the player).
   Who feels what (the events and who they go to are the PS2 version's; the effects are ours):
   the dunker, the player hanging, the blocker and the player landing each feel their own effect; on a
   hit the bumped player feels "bumped" and the runner "ran into"; on a hard hit only the player knocked
   feels it. A hard hit is followed at once by an ordinary hit for the same pair: the knocked player's
   "bumped" is then not started, because "knocked hard" outranks it (the project owner's choice, 5 Dec 2026). */
static void rumble_event(int which, const uint32_t *event)
{
    int court_a = -1, court_b = -1;
    int pad_a = rumble_pad_of(event[1], &court_a);
    int pad_b = kRumbleSites[which].players == 2 ? rumble_pad_of(event[2], &court_b) : -1;
    if (kRumbleSites[which].players == 2)
        g_log.line("rumble event: %s, court player %d (pad %d) by court player %d (pad %d), value %ld", kRumbleSites[which].name,
                   court_a, pad_a + 1, court_b, pad_b + 1, (long)(int32_t)event[3]);
    else
        g_log.line("rumble event: %s, court player %d (pad %d)", kRumbleSites[which].name, court_a, pad_a + 1);
    switch (which) {
    case kEvDunk:            g_pads.play(pad_a, kRumbleDunk); break;
    case kEvRimHang:         g_pads.play(pad_a, kRumbleRimHang); break;
    case kEvBlock:           g_pads.play(pad_a, kRumbleBlock); break;
    case kEvPlayerHit:       g_pads.play(pad_a, kRumbleBumped);
                             g_pads.play(pad_b, kRumbleRanInto); break;
    case kEvPlayerHitHard:   g_pads.play(pad_a, kRumbleKnockedHard); break;
    case kEvPlayerHitGround: g_pads.play(pad_a, kRumbleHitGround); break;
    }
}

typedef void (__thiscall *dispatch_fn)(void *listeners, const uint32_t *event);

static void __thiscall h_dispatch(void *listeners, const uint32_t *event)
{
    int i;
    for (i = 0; i < kRumbleEvents; i++) if (event[0] == kRumbleSites[i].descriptor) { rumble_event(i, event); break; }
    ((dispatch_fn)0x0048A3D0)(listeners, event);
}

static void rumble_hooks(void)
{
    int i, n = 0;
    for (i = 0; i < kRumbleEvents; i++) {
        char what[64];
        _snprintf(what, sizeof what, "rumble event \"%s\"", kRumbleSites[i].name);
        n += patch_call(kRumbleSites[i].call, kRumbleSites[i].was, (void *)h_dispatch, what);
    }
    g_log.line("rumble: %d of %d match events hooked", n, kRumbleEvents);
    {
        static const struct { uint32_t call; BYTE was[5]; } movie[3] = {
            { 0x004F6D41, { 0xE8, 0xCA, 0xDB, 0x11, 0x00 } }, { 0x004F6DA8, { 0xE8, 0x63, 0xDB, 0x11, 0x00 } }, { 0x004F6DDD, { 0xE8, 0x2E, 0xDB, 0x11, 0x00 } } };
        for (i = 0; i < 3; i++) patch_call(movie[i].call, movie[i].was, (void *)movie_stub, "pad extras: movie marker");
    }
}
