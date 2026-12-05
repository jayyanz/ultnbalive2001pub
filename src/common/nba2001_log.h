/*
 * The loggers' log file (thrash_log, ddraw_log): lines with the time since the start in ms,
 * collected in a buffer the logger supplies and written when it fills or on flush().
 * C++ style level 1 (Release 3). Include after nba2001_types.h.
 *
 * No constructor: a global one is all zero until init(), which DllMain calls (nothing here
 * may depend on the C runtime having run constructors first).
 */
#ifndef NBA2001_LOG_H
#define NBA2001_LOG_H

#include <stdarg.h>
#include <string.h>
#include "nba2001_types.h"

namespace nba2001 {

class BufferedLog {
public:
    enum { kLongestLine = 1200 };

    /* buf: the buffer (keep it at namespace scope); line_cap: lines are cut at this length, kLongestLine at most */
    void init(char *buf, int cap, int line_cap)
    {
        QueryPerformanceFrequency(&qpf_);
        QueryPerformanceCounter(&qpc0_);
        cs_.init();
        file_ = INVALID_HANDLE_VALUE;
        buf_ = buf; cap_ = cap; used_ = 0; line_cap_ = line_cap;
    }
    void open(const char *path)
    {
        file_ = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    }
    double now_ms() const
    {
        LARGE_INTEGER t;
        QueryPerformanceCounter(&t);
        return (double)(t.QuadPart - qpc0_.QuadPart) * 1000.0 / (double)qpf_.QuadPart;
    }
    void line(const char *fmt, ...)
    {
        char line[kLongestLine];
        int n;
        va_list ap;
        if (file_ == INVALID_HANDLE_VALUE) return;
        n = _snprintf(line, 32, "[%10.1f] ", now_ms());
        va_start(ap, fmt);
        n += _vsnprintf(line + n, line_cap_ - n - 3, fmt, ap);
        va_end(ap);
        if (n < 0 || n > line_cap_ - 3) n = line_cap_ - 3;
        line[n++] = '\r';
        line[n++] = '\n';
        Lock lock(cs_);
        if (used_ + n > cap_) flush_locked();
        for (int i = 0; i < n; i++) buf_[used_ + i] = line[i];   /* not memcpy: thrash_log does not import it */
        used_ += n;
    }
    void flush() { Lock lock(cs_); flush_locked(); }
    void close()
    {
        Lock lock(cs_);
        flush_locked();
        if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
        file_ = INVALID_HANDLE_VALUE;
    }
    CriticalSection &cs() { return cs_; }       /* the loggers guard their own tables with it too */

private:
    void flush_locked()
    {
        DWORD w;
        if (used_ && file_ != INVALID_HANDLE_VALUE) WriteFile(file_, buf_, (DWORD)used_, &w, NULL);
        used_ = 0;
    }

    HANDLE file_;
    CriticalSection cs_;
    char *buf_;
    int cap_, used_, line_cap_;
    LARGE_INTEGER qpf_, qpc0_;
};

}  /* namespace nba2001 */

#endif
