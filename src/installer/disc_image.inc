/*
 * disc_image.inc - reads the NBA Live 2001 disc from an image file, for the installer (from 0.3.0).
 *
 * Forms: a plain .iso (2,048-byte sectors) and raw images with 2,352-byte sectors (.bin from a .cue,
 * .img), Mode 1 (data at +16) or Mode 2 Form 1 (data at +24), and raw images with 96 bytes of
 * subchannel after each sector (2,448). The form is found from the image itself (the volume
 * descriptor in sector 16), so the extension does not matter; a .cue names its data file. The data
 * track must be the first. Names: the Joliet tree (long names, as Windows shows the disc) when the
 * image has one, otherwise ISO 9660's own; matched ignoring case and the ";1" version.
 *
 * After the NBA Live 99 project's isoread.inc, with Joliet added and Windows calls in place of
 * stdio: reads are ReadFile at an offset given in an OVERLAPPED (a plain handle reads synchronously
 * there), so the installer's import table does not grow.
 */

class DiscImage {
public:
    struct Entry { char name[MAX_PATH]; DWORD lba, size; bool dir; };
    typedef bool (*ListFn)(const Entry &e, void *ctx);      /* false stops the listing */

    ~DiscImage() { close(); }
    bool is_open() const { return file_.ok(); }
    void close() { file_.close(); }
    DWORD stride() const { return stride_; }
    DWORD data_offset() const { return off_; }
    bool joliet() const { return joliet_; }
    DWORD root_lba() const { return root_lba_; }
    DWORD root_size() const { return root_size_; }
    const char *data_file() const { return data_; }

    /* opens an image (or a .cue and the file it names); why it failed is in why() */
    bool open(const char *path)
    {
        static const DWORD forms[5][2] = { { 2048, 0 }, { 2352, 16 }, { 2352, 24 }, { 2448, 16 }, { 2448, 24 } };
        unsigned char s[2048];
        size_t n = strlen(path);
        close(); why_ = ""; joliet_ = false;
        _snprintf(data_, sizeof data_, "%s", path); data_[sizeof data_ - 1] = 0;
        if (n > 4 && !lstrcmpiA(path + n - 4, ".cue") && !cue_data(path)) return false;
        file_.reset(CreateFileA(data_, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, NULL));
        if (!file_.ok()) { why_ = "cannot be opened"; return false; }
        for (int i = 0; i < 5; i++) {
            stride_ = forms[i][0]; off_ = forms[i][1];
            if (sector(16, s) && s[0] == 1 && !memcmp(s + 1, "CD001", 5) && s[6] == 1) {
                root_lba_ = le32(s + 156 + 2); root_size_ = le32(s + 156 + 10);
                find_joliet();
                return true;
            }
        }
        close();
        why_ = "is not a CD image this installer can read (no ISO 9660 volume in its first track)";
        return false;
    }
    const char *why() const { return why_; }

    /* every entry of a folder but "." and ".."; false on a read error */
    bool list(DWORD lba, DWORD size, ListFn fn, void *ctx) const
    {
        unsigned char s[2048];
        for (DWORD done = 0; done < size; done += 2048, lba++) {
            DWORD o = 0;
            if (!sector(lba, s)) return false;
            while (o < 2048 && s[o]) {
                DWORD len = s[o], nl = s[o + 32];
                Entry e;
                if (len < 34 || o + len > 2048 || 33 + nl > len) return false;
                if (!(nl == 1 && (s[o + 33] == 0 || s[o + 33] == 1)) && !(s[o + 25] & 4)) {   /* not . .. or associated */
                    if (!name_of(s + o + 33, nl, e.name, sizeof e.name)) return false;
                    e.lba = le32(s + o + 2); e.size = le32(s + o + 10); e.dir = (s[o + 25] & 2) != 0;
                    if (!fn(e, ctx)) return true;
                }
                o += len;
            }
        }
        return true;
    }

    /* a path from the root ('\' or '/'), matched ignoring case */
    bool lookup(const char *path, Entry *out) const
    {
        DWORD lba = root_lba_, size = root_size_;
        char part[MAX_PATH];
        for (;;) {
            Find f;
            size_t k = 0;
            while (*path == '\\' || *path == '/') path++;
            if (!*path) return false;
            while (*path && *path != '\\' && *path != '/' && k < sizeof part - 1) part[k++] = *path++;
            part[k] = 0;
            f.want = part; f.ok = false;
            if (!list(lba, size, find_fn, &f) || !f.ok) return false;
            while (*path == '\\' || *path == '/') path++;
            if (!*path) { *out = f.found; return true; }
            if (!f.found.dir) return false;
            lba = f.found.lba; size = f.found.size;
        }
    }

    /* n bytes of a file from offset off */
    bool read(const Entry &e, DWORD off, unsigned char *out, DWORD n) const
    {
        if (off > e.size || n > e.size - off) return false;
        if (stride_ == 2048) {                       /* whole runs at once */
            unsigned long long pos = (unsigned long long)e.lba * 2048 + off;
            return read_at(pos, out, n);
        }
        unsigned char s[2048];
        while (n) {
            DWORD lba = e.lba + off / 2048, in = off % 2048, k = 2048 - in < n ? 2048 - in : n;
            if (!sector(lba, s)) return false;
            memcpy(out, s + in, k);
            out += k; off += k; n -= k;
        }
        return true;
    }

private:
    struct Find { const char *want; Entry found; bool ok; };
    static bool find_fn(const Entry &e, void *ctx)
    {
        Find *f = (Find *)ctx;
        if (!lstrcmpiA(e.name, f->want)) { f->found = e; f->ok = true; return false; }
        return true;
    }

    static DWORD le32(const unsigned char *p) { return (DWORD)p[0] | (DWORD)p[1] << 8 | (DWORD)p[2] << 16 | (DWORD)p[3] << 24; }

    bool read_at(unsigned long long pos, void *out, DWORD n) const
    {
        OVERLAPPED ov;
        DWORD rd = 0;
        memset(&ov, 0, sizeof ov);
        ov.Offset = (DWORD)pos; ov.OffsetHigh = (DWORD)(pos >> 32);
        return ReadFile(file_, out, n, &rd, &ov) && rd == n;
    }

    bool sector(DWORD lba, unsigned char *out) const
    {
        return read_at((unsigned long long)lba * stride_ + off_, out, 2048);
    }

    /* a Joliet supplementary volume descriptor (escape %/@, %/C or %/E) after the primary one */
    void find_joliet()
    {
        unsigned char s[2048];
        for (DWORD lba = 17; lba < 32 && sector(lba, s) && !memcmp(s + 1, "CD001", 5) && s[0] != 255; lba++) {
            if (s[0] == 2 && s[88] == '%' && s[89] == '/' && (s[90] == '@' || s[90] == 'C' || s[90] == 'E')) {
                root_lba_ = le32(s + 156 + 2); root_size_ = le32(s + 156 + 10);
                joliet_ = true;
                return;
            }
        }
    }

    /* the name of a directory record: UCS-2 (big endian) under Joliet, else ISO 9660's; ";1" and a
       trailing "." (a name with no extension) taken off */
    bool name_of(const unsigned char *p, DWORD nl, char *out, size_t cap) const
    {
        size_t k = 0;
        if (joliet_) {
            WCHAR w[MAX_PATH];
            DWORD i, m = nl / 2;
            if (m >= MAX_PATH) return false;
            for (i = 0; i < m; i++) w[i] = (WCHAR)(p[2 * i] << 8 | p[2 * i + 1]);
            {                                        /* ";1" */
                DWORD j = m;
                while (j && w[j - 1] >= '0' && w[j - 1] <= '9') j--;
                if (j && j < m && w[j - 1] == ';') m = j - 1;
            }
            w[m] = 0;
            if (!WideCharToMultiByte(CP_ACP, 0, w, -1, out, (int)cap, NULL, NULL)) return false;
            k = strlen(out);
        } else {
            for (; k < nl && k < cap - 1 && p[k] != ';'; k++) out[k] = (char)p[k];
            out[k] = 0;
        }
        if (k && out[k - 1] == '.') out[k - 1] = 0;
        return out[0] != 0;
    }

    /* the data file a .cue names: its first FILE line, relative to the .cue's folder */
    bool cue_data(const char *cue)
    {
        char text[4096], *p, *q;
        DWORD rd = 0;
        const char *slash = NULL;
        Handle f(CreateFileA(cue, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL));
        if (!f.ok() || !ReadFile(f, text, sizeof text - 1, &rd, NULL)) { why_ = "cannot be read"; return false; }
        text[rd] = 0;
        for (p = text; *p; ) {
            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
            if (!_strnicmp_(p, "FILE", 4) && (p[4] == ' ' || p[4] == '\t')) {
                p += 5;
                while (*p == ' ' || *p == '\t') p++;
                if (*p == '"') { q = ++p; while (*q && *q != '"' && *q != '\n') q++; }
                else { q = p; while (*q && *q != ' ' && *q != '\t' && *q != '\r' && *q != '\n') q++; }
                if (q == p) break;
                *q = 0;
                for (const char *s = cue; *s; s++) if (*s == '\\' || *s == '/') slash = s;
                if ((p[0] && p[1] == ':') || p[0] == '\\' || p[0] == '/') slash = NULL;   /* a full path already */
                if (slash) _snprintf(data_, sizeof data_, "%.*s%s", (int)(slash - cue + 1), cue, p);
                else _snprintf(data_, sizeof data_, "%s", p);
                data_[sizeof data_ - 1] = 0;
                return true;
            }
            while (*p && *p != '\n') p++;
        }
        why_ = "names no data file (no FILE line)";
        return false;
    }

    static int _strnicmp_(const char *a, const char *b, size_t n)
    {
        for (; n; n--, a++, b++) {
            int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b);
            if (x != y) return x - y;
            if (!x) return 0;
        }
        return 0;
    }

    Handle file_;
    DWORD stride_ = 2048, off_ = 0, root_lba_ = 0, root_size_ = 0;
    bool joliet_ = false;
    char data_[MAX_PATH];
    const char *why_ = "";
};
