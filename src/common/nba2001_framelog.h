/*
 * The frame record (Release 4, spike S4.1; Debug build, [core] FrameLog=1): one row of whole numbers per
 * frame, kept in memory by the game's main thread and written to logs\<session>\<name> by a thread of
 * its own once a second, so that recording costs the frame nothing but a few stores. The core keeps
 * the record; the wrapper hands it its part of each row (see FrameLog in the core). Times are the
 * performance counter in microseconds. tools/framelog.py reads the file.
 *
 * One writer of rows (the main thread) and one reader (the file thread): no lock. If the file thread
 * falls a whole ring behind, rows are lost and the file says how many.
 * Include after nba2001_build.h (the log folder) and nba2001_runtime.h.
 */
#ifndef NBA2001_FRAMELOG_H
#define NBA2001_FRAMELOG_H

namespace nba2001 {
namespace {

class FrameRecorder {
public:
    enum { kCols = 22, kRows = 1 << 15 };

    /* header: the column names, comma separated, no line end; cols of them. Returns 0 if it could not start. */
    int start(const char *game_dir, const char *name, const char *header, int cols)
    {
        char path[MAX_PATH], line[400];
        DWORD w;
        int n;
        if (rows_) return 1;
        cols_ = cols > kCols ? (int)kCols : cols;
        QueryPerformanceFrequency(&freq_);
        rows_ = store_;                                 /* in the module's zeroed data: no memory call */
        nba2001_log_path(game_dir, name, path, sizeof path);
        file_ = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file_ == INVALID_HANDLE_VALUE) { rows_ = NULL; return 0; }
        n = _snprintf(line, sizeof line, "%s\r\n", header);
        WriteFile(file_, line, (DWORD)n, &w, NULL);
        CloseHandle(CreateThread(NULL, 0, writer, this, 0, NULL));
        return 1;
    }
    int on() const { return rows_ != NULL; }

    /* the performance counter now, in microseconds */
    LONGLONG now_us() const
    {
        LARGE_INTEGER t;
        QueryPerformanceCounter(&t);
        return to_us(t.QuadPart);
    }
    LONGLONG to_us(LONGLONG qpc) const { return qpc / freq_.QuadPart * 1000000 + qpc % freq_.QuadPart * 1000000 / freq_.QuadPart; }

    /* one row; v has the number of columns given to start() */
    void add(const LONGLONG *v)
    {
        LONGLONG *r;
        int i;
        if (!rows_) return;
        r = rows_ + (size_t)(head_ & (kRows - 1)) * kCols;
        for (i = 0; i < cols_; i++) r[i] = v[i];
        head_++;                                        /* the file thread reads rows below head_ only */
    }

private:
    static DWORD WINAPI writer(LPVOID self) { ((FrameRecorder *)self)->run(); return 0; }
    void run()
    {
        static char out[1 << 16];                       /* one recorder per module */
        for (;;) {
            LONG head;
            int used = 0;
            DWORD w;
            Sleep(1000);
            head = head_;
            if (head - tail_ > kRows) {
                used = _snprintf(out, 200, "# %ld rows lost (the file thread fell behind)\r\n", (long)(head - tail_ - kRows));
                tail_ = head - kRows;
            }
            while (tail_ != head) {
                const LONGLONG *r = rows_ + (size_t)(tail_ & (kRows - 1)) * kCols;
                int i;
                for (i = 0; i < cols_; i++) used += _snprintf(out + used, 24, i ? ",%I64d" : "%I64d", r[i]);
                out[used++] = '\r'; out[used++] = '\n';
                tail_++;
                if (used > (int)sizeof out - kCols * 24 - 4) { WriteFile(file_, out, (DWORD)used, &w, NULL); used = 0; }
            }
            if (used) WriteFile(file_, out, (DWORD)used, &w, NULL);
        }
    }

    LONGLONG *rows_;
    LONGLONG store_[kRows * kCols];
    HANDLE file_;
    LARGE_INTEGER freq_;
    int cols_;
    volatile LONG head_;
    LONG tail_;
};

}  /* unnamed namespace */
}  /* namespace nba2001 */

#endif
