/*
 * Small C++ helpers shared by every part (C++ style level 1, Release 3): wrappers that close
 * handles, files and COM objects on their own, and a small array of our own.
 *
 * The rules of README.md ("C++ rules") hold: no exceptions, no RTTI, msvcrt only. So nothing
 * here uses new or delete (that would need libstdc++), nothing is virtual, and memory comes
 * from malloc. Include after <windows.h>, at file scope (not inside an extern "C" block:
 * templates cannot have C linkage).
 */
#ifndef NBA2001_TYPES_H
#define NBA2001_TYPES_H

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

namespace nba2001 {

/* A kernel handle (file, thread, event) closed when it goes out of scope. */
class Handle {
public:
    constexpr Handle() : h_(INVALID_HANDLE_VALUE) {}
    explicit Handle(HANDLE h) : h_(h) {}
    ~Handle() { close(); }
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;

    bool ok() const { return h_ != INVALID_HANDLE_VALUE && h_ != NULL; }
    HANDLE get() const { return h_; }
    operator HANDLE() const { return h_; }
    void reset(HANDLE h) { close(); h_ = h; }
    HANDLE release() { HANDLE h = h_; h_ = INVALID_HANDLE_VALUE; return h; }
    void close() { if (ok()) CloseHandle(h_); h_ = INVALID_HANDLE_VALUE; }

private:
    HANDLE h_;
};

/*
 * A critical section, and Lock, which holds it for a scope. init() and done() are called by
 * hand (from DllMain) so that a global one needs no constructor run by the C runtime.
 */
class CriticalSection {
public:
    void init() { InitializeCriticalSection(&cs_); }
    void done() { DeleteCriticalSection(&cs_); }
    void enter() { EnterCriticalSection(&cs_); }
    void leave() { LeaveCriticalSection(&cs_); }

private:
    CRITICAL_SECTION cs_;
};

class Lock {
public:
    explicit Lock(CriticalSection &cs) : cs_(cs) { cs_.enter(); }
    ~Lock() { cs_.leave(); }
    Lock(const Lock &) = delete;
    Lock &operator=(const Lock &) = delete;

private:
    CriticalSection &cs_;
};

/* A FindFirstFileA search closed when it goes out of scope. */
class FindHandle {
public:
    FindHandle(const char *pattern, WIN32_FIND_DATAA *fd) : h_(FindFirstFileA(pattern, fd)) {}
    ~FindHandle() { if (ok()) FindClose(h_); }
    FindHandle(const FindHandle &) = delete;
    FindHandle &operator=(const FindHandle &) = delete;

    bool ok() const { return h_ != INVALID_HANDLE_VALUE; }
    bool next(WIN32_FIND_DATAA *fd) const { return FindNextFileA(h_, fd) != 0; }

private:
    HANDLE h_;
};

/* A C runtime file (msvcrt FILE) closed when it goes out of scope. */
class CFile {
public:
    constexpr CFile() : f_(NULL) {}
    ~CFile() { close(); }
    CFile(const CFile &) = delete;
    CFile &operator=(const CFile &) = delete;

    bool open(const char *path, const char *mode) { close(); f_ = fopen(path, mode); return f_ != NULL; }
    bool ok() const { return f_ != NULL; }
    FILE *get() const { return f_; }
    void close() { if (f_) fclose(f_); f_ = NULL; }

private:
    FILE *f_;
};

/*
 * A COM object released when it goes out of scope. The COM headers are used in their C form
 * (CINTERFACE, nba2001_cxx.h), so Release is called through lpVtbl.
 */
template <class T> class ComRef {
public:
    constexpr ComRef() : p_(NULL) {}
    ~ComRef() { reset(); }
    ComRef(const ComRef &) = delete;
    ComRef &operator=(const ComRef &) = delete;

    T *get() const { return p_; }
    T **out() { reset(); return &p_; }          /* for calls that hand an object back */
    T *operator->() const { return p_; }
    explicit operator bool() const { return p_ != NULL; }
    void reset() { if (p_) p_->lpVtbl->Release(p_); p_ = NULL; }
    T *release() { T *p = p_; p_ = NULL; return p; }

private:
    T *p_;
};

/*
 * A growing array of plain structs (no constructors or destructors are run on the items;
 * they are copied as bytes). add() returns NULL when memory runs out.
 */
template <class T> class Array {
public:
    constexpr Array() : items_(NULL), count_(0), cap_(0) {}
    ~Array() { free(items_); }
    Array(const Array &) = delete;
    Array &operator=(const Array &) = delete;

    int count() const { return count_; }
    T &operator[](int i) { return items_[i]; }
    const T &operator[](int i) const { return items_[i]; }
    T *begin() { return items_; }
    T *end() { return items_ + count_; }
    void clear() { count_ = 0; }                 /* keeps the memory for the next use */
    T *add()
    {
        if (count_ == cap_) {
            int nc = cap_ ? cap_ * 2 : 1024;
            T *n = (T *)realloc(items_, (size_t)nc * sizeof(T));
            if (!n) return NULL;
            items_ = n; cap_ = nc;
        }
        return &items_[count_++];
    }

private:
    T *items_;
    int count_, cap_;
};

}  /* namespace nba2001 */

#endif
