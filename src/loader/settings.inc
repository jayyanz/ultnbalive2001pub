/*
 * ultnbalive2001.ini (included by loader.cpp). Releases ship ultnbalive2001.ini.default, never the player's file.
 *   - no ultnbalive2001.ini: it is made from the default. If there is an nba2001fix.ini (0.1.0 to 0.4.0's first
 *     builds), the settings the player changed there are carried over; nba2001fix.ini itself is not touched.
 *   - an older ultnbalive2001.ini: settings it does not mention yet are added, with their text. A file without any
 *     of our text (the player cleared it out) is left as it is.
 * The default lists every setting as a comment, "; Key=value   text", so a line without ";" is one the player (or
 * the in-game menu) has set.
 */
struct IniText {
    enum { kMaxLines = 2000 };
    char *buf;
    const char *line[kMaxLines];
    int n;
    bool read(const char *path)
    {
        DWORD size, got = 0;
        buf = NULL; n = 0;
        Handle h(CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL));
        if (!h.ok()) return false;
        size = GetFileSize(h, NULL);
        if (size > 400000 || !(buf = (char *)malloc(size + 1))) return false;
        if (size && (!ReadFile(h, buf, size, &got, NULL) || got != size)) { free(buf); buf = NULL; return false; }
        buf[size] = 0;
        for (char *p = buf; *p && n < kMaxLines; ) {
            char *e = p;
            line[n++] = p;
            while (*e && *e != '\n') e++;
            p = *e ? e + 1 : e;
            *e = 0;
            if (e > line[n - 1] && e[-1] == '\r') e[-1] = 0;
        }
        return true;
    }
};

struct IniKey { char section[32], key[48], value[200]; };

static bool ini_section(const char *l, char out[32])
{
    const char *e;
    while (*l == ' ' || *l == '\t') l++;
    if (*l != '[' || !(e = strchr(l, ']')) || e - l > 31) return false;
    memcpy(out, l + 1, (size_t)(e - l - 1)); out[e - l - 1] = 0;
    return true;
}
static bool ini_pair(const char *l, IniKey *k, bool word)        /* Key=value; word: the value ends at a space (our text follows it) */
{
    size_t n = 0;
    while (((*l | 0x20) >= 'a' && (*l | 0x20) <= 'z') || (*l >= '0' && *l <= '9') || *l == '_') { if (n < sizeof k->key - 1) k->key[n++] = *l; l++; }
    k->key[n] = 0;
    if (!word) while (*l == ' ' || *l == '\t') l++;
    if (!n || *l != '=') return false;
    l++;
    while (!word && (*l == ' ' || *l == '\t')) l++;
    for (n = 0; *l && n < sizeof k->value - 1 && !(word && (*l == ' ' || *l == '\t')); l++) k->value[n++] = *l;
    while (n && (k->value[n - 1] == ' ' || k->value[n - 1] == '\t')) n--;
    k->value[n] = 0;
    return true;
}
/* "; Key=value   text": a setting as the default lists it */
static bool ini_listed(const char *l, IniKey *k) { return l[0] == ';' && l[1] == ' ' && ini_pair(l + 2, k, true); }
/* "Key=value": one that is set */
static bool ini_set(const char *l, IniKey *k) { while (*l == ' ' || *l == '\t') l++; return ini_pair(l, k, false); }
static bool ini_more(const char *l) { return l[0] == ';' && l[1] == ' ' && l[2] == ' '; }       /* the next line of a setting's text */
static bool ini_blank(const char *l) { while (*l == ' ' || *l == '\t') l++; return !*l; }

static bool ini_mentions(const IniText &t, const char *section, const char *key, char *value)
{
    char cur[32] = "";
    IniKey k;
    for (int i = 0; i < t.n; i++) {
        if (ini_section(t.line[i], cur)) continue;
        if (_stricmp(cur, section) || (!ini_listed(t.line[i], &k) && !ini_set(t.line[i], &k)) || _stricmp(k.key, key)) continue;
        if (value) strcpy(value, k.value);
        return true;
    }
    return false;
}

class IniOut {
public:
    IniOut() : n_(0), cap_(600000), buf_((char *)malloc(600000)) {}
    ~IniOut() { free(buf_); }
    void line(const char *s)
    {
        size_t l = strlen(s);
        if (!buf_ || n_ + l + 2 > cap_) return;
        memcpy(buf_ + n_, s, l); n_ += l;
        buf_[n_++] = '\r'; buf_[n_++] = '\n';
    }
    DWORD save(const char *path) { return buf_ ? file_swap_in(path, buf_, n_) : ERROR_NOT_ENOUGH_MEMORY; }
private:
    size_t n_, cap_;
    char *buf_;
};

/* `base` with the lines of `add` put at the end of their sections (a section it does not have comes last) */
typedef void (*ini_add_fn)(IniOut &out, const char *section, void *ctx);
static void ini_merge(const IniText &base, IniOut &out, ini_add_fn add, void *ctx)
{
    char cur[32] = "", next[32];
    int i, blanks = 0;
    for (i = 0; i <= base.n; i++) {
        bool end = i == base.n, sec = !end && ini_section(base.line[i], next);
        if (end || sec) {
            if (cur[0]) add(out, cur, ctx);
            if (sec && i && !blanks) blanks = 1;
            while (!end && blanks > 0) { out.line(""); blanks--; }
            blanks = 0;
            if (end) break;
            strcpy(cur, next);
        } else if (ini_blank(base.line[i])) { blanks++; continue; }
        while (blanks > 0) { out.line(""); blanks--; }
        out.line(base.line[i]);
    }
}

/* settings whose default changed since nba2001fix.ini (standard 24: the start-up skips are on from 0.4.0) */
static bool was_default(const char *section, const char *key, const char *value)
{
    static const char *const skips[] = { "SkipEaMovie", "SkipIntroMovie", "SkipLegal", "SkipLogos", "SkipTitle" };
    for (const char *k : skips) if (!_stricmp(section, "core") && !_stricmp(key, k)) return !strcmp(value, "0");
    return false;
}

enum { kMaxCarried = 200 };
struct Carried { IniKey k[kMaxCarried]; int n; };
static void carried_add(IniOut &out, const char *section, void *ctx)
{
    Carried *c = (Carried *)ctx;
    for (int i = 0; i < c->n; i++) if (!_stricmp(c->k[i].section, section)) {
        char l[300];
        _snprintf(l, sizeof l, "%s=%s", c->k[i].key, c->k[i].value); l[sizeof l - 1] = 0;
        out.line(l);
    }
}
struct Newer { const IniText *def, *mine; int added; };
static void newer_add(IniOut &out, const char *section, void *ctx)
{
    Newer *w = (Newer *)ctx;
    char cur[32] = "";
    IniKey k;
    for (int i = 0; i < w->def->n; i++) {
        if (ini_section(w->def->line[i], cur) || _stricmp(cur, section)) continue;
        if (!ini_listed(w->def->line[i], &k) || ini_mentions(*w->mine, section, k.key, NULL)) continue;
        out.line(w->def->line[i]);
        while (i + 1 < w->def->n && ini_more(w->def->line[i + 1])) out.line(w->def->line[++i]);
        w->added++;
    }
}

/* what was done, for the log */
static void settings_make(const char *dir, char *said, int cap)
{
    static IniText def, mine, old;
    static Carried c;
    char ini[MAX_PATH], dpath[MAX_PATH], opath[MAX_PATH], cur[32] = "", v[200];
    DWORD err;
    int i;
    _snprintf(ini, sizeof ini, "%sultnbalive2001.ini", dir);
    _snprintf(dpath, sizeof dpath, "%sultnbalive2001.ini.default", dir);
    _snprintf(opath, sizeof opath, "%snba2001fix.ini", dir);
    bool have_def = def.read(dpath);
    if (GetFileAttributesA(ini) != INVALID_FILE_ATTRIBUTES) {
        Newer w = { &def, &mine, 0 };
        IniKey k;
        int listed = 0;
        _snprintf(said, cap, "using the existing ultnbalive2001.ini");
        if (!have_def || !mine.read(ini) || mine.n >= IniText::kMaxLines) return;
        for (i = 0; i < mine.n; i++) listed += ini_listed(mine.line[i], &k);
        if (!listed) return;
        IniOut out;
        ini_merge(mine, out, newer_add, &w);
        if (!w.added) return;
        err = out.save(ini);
        if (err) _snprintf(said, cap, "%d new settings could not be added to ultnbalive2001.ini (error %lu)", w.added, err);
        else _snprintf(said, cap, "%d new settings added to ultnbalive2001.ini", w.added);
        return;
    }
    if (GetLastError() != ERROR_FILE_NOT_FOUND) { _snprintf(said, cap, "ultnbalive2001.ini cannot be reached (error %lu)", GetLastError()); return; }
    if (!have_def) { _snprintf(said, cap, "no ultnbalive2001.ini or ultnbalive2001.ini.default (built-in defaults)"); return; }
    bool from_old = old.read(opath);
    if (!from_old && GetFileAttributesA(opath) != INVALID_FILE_ATTRIBUTES) {
        _snprintf(said, cap, "nba2001fix.ini cannot be read: ultnbalive2001.ini not made yet (built-in defaults)");
        return;
    }
    for (i = 0; from_old && i < old.n && c.n < kMaxCarried; i++) {
        IniKey k;
        if (ini_section(old.line[i], cur) || !cur[0] || !ini_set(old.line[i], &k)) continue;
        strcpy(k.section, cur);
        if (!_stricmp(cur, "launcher")) {                       /* what is left of the launcher's settings */
            if (_stricmp(k.key, "Args") && _stricmp(k.key, "Quiet")) continue;
            strcpy(k.section, "loader");
        }
        if (!_stricmp(k.key, "CRT") && !_stricmp(k.value, "auto")) strcpy(k.value, "standard");          /* names of earlier builds */
        if (!_stricmp(k.key, "CRTResolution") && k.value[0] >= '0' && k.value[0] <= '9')
            strcpy(k.value, k.value[0] == '2' ? "ld" : k.value[0] == '4' ? "sd" : "fullhd");
        if (!k.value[0] || (ini_mentions(def, k.section, k.key, v) && !_stricmp(v, k.value))) continue;       /* today's default: not a change */
        if (was_default(k.section, k.key, k.value)) continue;  /* the old default: the player did not choose it, today's applies */
        int j = 0;
        while (j < c.n && (_stricmp(c.k[j].section, k.section) || _stricmp(c.k[j].key, k.key))) j++;
        if (j == c.n) c.k[c.n++] = k;                           /* the first counts, as Windows reads the file */
    }
    IniOut out;
    ini_merge(def, out, carried_add, &c);
    err = out.save(ini);
    if (err) _snprintf(said, cap, "ultnbalive2001.ini could not be made (error %lu; built-in defaults)", err);
    else if (from_old) _snprintf(said, cap, "ultnbalive2001.ini made, %d changed settings carried over from nba2001fix.ini", c.n);
    else _snprintf(said, cap, "ultnbalive2001.ini made from ultnbalive2001.ini.default (first start)");
}
