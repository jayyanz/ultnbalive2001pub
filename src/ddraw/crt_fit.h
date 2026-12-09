/*
 * CRT resolution ([ddraw] CRTResolution): how many lines the simulated CRT draws on a screen of any height.
 * The four levels are targets, named after the TV standards:
 *   ld 240 (PS1 on a TV), sd 480 (PS2), hd 720, fullhd 1080 (the HD tubes and good computer monitors).
 * The rule that matters: every line gets the same whole number of screen rows, two or more. A line of 2.25 rows
 * (960 lines on 2160 rows) makes the dark gaps come and go in coarse bands.
 *   filling the screen: the line count bends (1080 rows: ld 270, sd 540)
 *   Scaling=integer:    the line count is exact, the picture as large as fits, black around it (1080 rows: 960)
 * Where a line would have fewer than two rows there is no room for the gaps: the picture keeps the level's detail and
 * only the mask is drawn.
 * art = the picture is a menu: 480 rows of art, best on 480 lines. From four rows a line up, uneven rows are hardly seen, so it
 * keeps 480 there (2160 rows: 4.5 each); ld menus are drawn as sd, 240 lines cannot show their text.
 */
#ifndef CRT_FIT_H
#define CRT_FIT_H
struct CrtFit {
    unsigned lines;          /* the CRT's lines */
    unsigned rows;           /* screen rows a line; 0 = not a whole number (menus, above) */
    unsigned height;         /* the picture on the screen */
    int mask_only;
    bool operator==(const CrtFit &o) const { return lines == o.lines && rows == o.rows && height == o.height && mask_only == o.mask_only; }
};
static inline CrtFit crt_fit(unsigned target, unsigned height, bool integer, bool art)
{
    CrtFit f = { target, 1, height, 0 };
    if (art && target < 480) f.lines = target = 480;
    if (integer) f.rows = height / target;
    else {
        if (art && target == 480 && height >= 4 * 480 && height % 480) { f.rows = 0; return f; }
        f.rows = (2 * height + target - 1) / (2 * target);                          /* the nearest; a half goes down, to more lines */
        if (f.rows == 2 && height * 10 < 2 * target * 17 / 2) f.rows = 1;           /* under 85% of the level's lines: no longer that level */
    }
    if (f.rows >= 2) {
        f.lines = integer ? target : height / f.rows;
        f.height = f.lines * f.rows;
    } else {
        f.rows = 1; f.mask_only = 1;
        if (f.lines > height) f.lines = height;
    }
    return f;
}
#endif
