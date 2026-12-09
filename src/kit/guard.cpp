/* ult kit: screen kept awake, Windows key blocked, told when the game goes to the back. See kit.h.
   The Windows key part is after ultpowerslide's src/psglide/gl_win.c. */
#include "kit.h"

namespace kit {
namespace {
Guard g_want;
volatile LONG g_awake, g_block, g_front;
HANDLE g_thread, g_wake, g_quit;
bool g_down[2];                                     /* a press we swallowed: its release is swallowed too, and no other */

bool ours_in_front()
{
    DWORD pid = 0;
    HWND w = GetForegroundWindow();
    return w && GetWindowThreadProcessId(w, &pid) && pid == GetCurrentProcessId();
}
LRESULT CALLBACK keys(int code, WPARAM wp, LPARAM lp)
{
    const KBDLLHOOKSTRUCT *k = (const KBDLLHOOKSTRUCT *)lp;
    if (code == HC_ACTION && (k->vkCode == VK_LWIN || k->vkCode == VK_RWIN)) {
        bool &down = g_down[k->vkCode == VK_RWIN];
        if (k->flags & LLKHF_UP) { if (down) { down = false; return 1; } }
        else if (down || (g_block && ours_in_front())) { down = true; return 1; }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}
DWORD WINAPI run(void *)
{
    HANDLE ev[2] = { g_quit, g_wake };
    HHOOK hook = nullptr;
    bool awake = false;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);         /* a slow key hook slows every key on the PC */
    for (;;) {
        bool front = ours_in_front();
        if (front != (g_front != 0)) { InterlockedExchange(&g_front, front); if (g_want.front_changed) g_want.front_changed(front); }
        if ((front && g_awake) != awake) {
            awake = !awake;
            SetThreadExecutionState(awake ? ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED : ES_CONTINUOUS);
        }
        bool hooked = (front && g_block) || g_down[0] || g_down[1];         /* stays until a swallowed key is let go */
        if (hooked && !hook) hook = SetWindowsHookExW(WH_KEYBOARD_LL, keys, GetModuleHandleW(nullptr), 0);
        if (!hooked && hook) { UnhookWindowsHookEx(hook); hook = nullptr; }
        DWORD r = MsgWaitForMultipleObjects(2, ev, FALSE, 100, QS_ALLINPUT);
        if (r == WAIT_OBJECT_0) break;
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    }
    if (hook) UnhookWindowsHookEx(hook);
    SetThreadExecutionState(ES_CONTINUOUS);
    return 0;
}
}

bool guard_start(const Guard &g)
{
    if (g_thread) return true;
    g_want = g;
    g_front = ours_in_front();
    guard_set(g.keep_awake, g.block_windows_key);
    g_quit = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_thread = CreateThread(nullptr, 0, run, nullptr, 0, nullptr);
    return g_thread != nullptr;
}
void guard_set(bool keep_awake, bool block)
{
    InterlockedExchange(&g_awake, keep_awake); InterlockedExchange(&g_block, block);
    if (g_wake) SetEvent(g_wake);
}
void guard_stop()
{
    if (!g_thread) return;
    SetEvent(g_quit); WaitForSingleObject(g_thread, 2000);
    CloseHandle(g_thread); CloseHandle(g_quit); CloseHandle(g_wake);
    g_thread = g_quit = g_wake = nullptr;
}
bool in_front() { return ours_in_front(); }
}
