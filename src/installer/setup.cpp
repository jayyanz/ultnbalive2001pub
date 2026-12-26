/* The installer's window and command line. Portable: nothing is written outside the chosen folder.
 *   /source <drive, folder or image>  /dest <folder>  [/extra1 <file> ...]  [/source2 <drive, folder or image>]
 *   [/update] [/nomusic] [/silent]
 * /source2 only where the game has a second source (ULT_SECOND_SOURCE in game.h); with /update it is the only source.
 * /silent runs without a window and returns an Exit code (install.h). */
#include <game.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <thread>

namespace {

const int kExtraCount = (int)game::kExtras.size();
enum { IdSource = 10, IdDisc, IdFolder, IdImage, IdDest, IdDestBrowse, IdState, IdUpdate, IdRepair, IdMusic, IdProgress, IdLog, IdPlay, IdInstall, IdClose, IdExtra = 100, IdExtraBrowse = 200,
       IdSource2 = 300, IdSource2Folder, IdSource2Image };
#ifdef ULT_SECOND_SOURCE
constexpr int kSecondRows = 1;
#else
constexpr int kSecondRows = 0;
#endif
constexpr UINT WmLog = WM_APP + 1, WmProgress = WM_APP + 2, WmDone = WM_APP + 3;

HWND g_wnd;
HFONT g_font, g_bold;
Context g_job;
bool g_busy;
int g_dpi = 96;
int S(int v) { return MulDiv(v, g_dpi, 96); }
HWND item(int id) { return GetDlgItem(g_wnd, id); }

std::wstring text_of(int id)
{
    std::wstring s(GetWindowTextLengthW(item(id)) + 1, 0);
    s.resize(GetWindowTextW(item(id), &s[0], (int)s.size()));
    size_t a = s.find_first_not_of(L" \""), b = s.find_last_not_of(L" \"");       /* pasted paths often come in quotes */
    return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1);
}
HWND add(const wchar_t *cls, const wchar_t *txt, DWORD style, int x, int y, int w, int h, int id, HFONT f = nullptr)
{
    HWND c = CreateWindowExW(!wcscmp(cls, L"EDIT") ? WS_EX_CLIENTEDGE : 0, cls, txt, WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), g_wnd, (HMENU)(INT_PTR)id, nullptr, nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)(f ? f : g_font), TRUE);
    return c;
}
void append_log(const std::wstring &l)
{
    int n = GetWindowTextLengthW(item(IdLog));
    SendMessageW(item(IdLog), EM_SETSEL, n, n);
    SendMessageW(item(IdLog), EM_REPLACESEL, FALSE, (LPARAM)(l + L"\r\n").c_str());
}

/* Windows' own Explorer-style box for files and folders: every drive Explorer shows, mapped network drives and
   Network included; a path can be typed or pasted. It opens at what is already in the edit box. */
bool browse(int edit, const wchar_t *title, bool folder, const wchar_t *filter_name = nullptr, const wchar_t *filter = nullptr)
{
    IFileOpenDialog *d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog, (void **)&d))) return false;
    DWORD f = 0;
    d->GetOptions(&f);
    d->SetOptions(f | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR | FOS_DONTADDTORECENT | (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
    d->SetTitle(title);
    COMDLG_FILTERSPEC types[2] = { { filter_name, filter }, { L"All files", L"*.*" } };
    if (filter) d->SetFileTypes(2, types);
    std::wstring at = text_of(edit);
    while (!at.empty() && !is_dir(at)) { size_t cut = at.find_last_of(L'\\'); at.resize(cut == std::wstring::npos ? 0 : cut); if (at.size() == 2) at += L'\\'; if (at.size() == 3 && !is_dir(at)) at.clear(); }
    IShellItem *it = nullptr;
    if (!at.empty() && SUCCEEDED(SHCreateItemFromParsingName(at.c_str(), nullptr, IID_IShellItem, (void **)&it))) { d->SetFolder(it); it->Release(); it = nullptr; }
    bool ok = false;
    if (SUCCEEDED(d->Show(g_wnd)) && SUCCEEDED(d->GetResult(&it))) {
        PWSTR p = nullptr;
        if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) { SetWindowTextW(item(edit), p); CoTaskMemFree(p); ok = true; }
        it->Release();
    }
    d->Release();
    return ok;
}

/* the Disc button: the next CD drive that holds the game */
void find_disc(bool tell)
{
    std::wstring now = text_of(IdSource), first, next;
    bool past = false;
    for (wchar_t c : cd_drives()) {
        std::wstring d = { c, L':', L'\\' }, err, root;
        auto disc = open_source(d, err);
        if (!disc || !find_game(*disc, root)) continue;
        if (first.empty()) first = d;
        if (past && next.empty()) next = d;
        if (d == now) past = true;
    }
    if (!first.empty()) SetWindowTextW(item(IdSource), (next.empty() ? first : next).c_str());
    else if (tell) MessageBoxW(g_wnd, (std::wstring(L"No drive holds the ") + game::kTitle + L" disc. Put it in, or use Folder... or Image...").c_str(), game::kTitle, MB_ICONINFORMATION);
}

void update_state()
{
    if (g_busy) return;
    std::wstring chosen = text_of(IdDest), d = resolve_dest(chosen), t;
    Target s = folder_state(d);
    bool installed = s == Target::Installed, update = installed && IsDlgButtonChecked(g_wnd, IdUpdate) == BST_CHECKED;
    switch (s) {
    case Target::Free: t = L"Installs to " + d; break;
    case Target::Installed: t = L"The game is already here. Your saves and settings are kept."; break;
    case Target::Other: t = d + L" holds other files: choose another folder."; break;
    case Target::Protected: t = L"Windows protects this folder, so the game could not save: choose another."; break;
    case Target::Invalid: t = L"Choose a folder, for example C:\\Games\\" + std::wstring(game::kTitle) + L"."; break;
    }
    SetWindowTextW(item(IdState), t.c_str());
    ShowWindow(item(IdUpdate), installed ? SW_SHOW : SW_HIDE);
    ShowWindow(item(IdRepair), installed ? SW_SHOW : SW_HIDE);
    for (int id : { IdSource, IdDisc, IdFolder, IdImage, IdMusic }) EnableWindow(item(id), !update);
    for (int i = 0; i < kExtraCount; i++) { EnableWindow(item(IdExtra + i), !update); EnableWindow(item(IdExtraBrowse + i), !update); }
    SetWindowTextW(item(IdInstall), update ? L"Update" : installed ? L"Repair" : L"Install");
    EnableWindow(item(IdInstall), s == Target::Free || installed);
}

void enable_all(bool on) { for (HWND c = GetWindow(g_wnd, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) { int id = GetDlgCtrlID(c); if (id >= IdSource && id != IdLog && id != IdProgress && id != IdClose && id != IdState) EnableWindow(c, on); } }

void start()
{
    Options o;
    o.source = text_of(IdSource);
    o.dest = resolve_dest(text_of(IdDest));
    for (int i = 0; i < kExtraCount; i++) o.extras.push_back(text_of(IdExtra + i));
    bool installed = folder_state(o.dest) == Target::Installed;
    o.mode = !installed ? Mode::New : IsDlgButtonChecked(g_wnd, IdUpdate) == BST_CHECKED ? Mode::Update : Mode::Repair;
    o.music = game::kCdMusic && IsDlgButtonChecked(g_wnd, IdMusic) == BST_CHECKED;
    if (kSecondRows) o.source2 = text_of(IdSource2);
    if (o.mode != Mode::Update && o.source.empty()) { MessageBoxW(g_wnd, L"Choose where the game comes from: your disc, a folder or a disc image.", game::kTitle, MB_ICONINFORMATION); return; }
    if (o.mode != Mode::Update && o.music) {                    /* said before the install starts, not after the copy */
        std::wstring err;
        auto d = open_source(o.source, err);
        if (d && !d->audio_tracks()) {
            if (MessageBoxW(g_wnd, L"This source has no CD music. An .iso, a folder and a mounted image never have it: only the disc itself, or a .cue with its .bin, does.\n\nInstall without the music?", game::kTitle, MB_YESNO | MB_ICONQUESTION) != IDYES) return;
            o.music = false;
        }
    }
    SetWindowTextW(item(IdDest), o.dest.c_str());
    g_job.o = o;
    g_job.cancel = false;
    g_busy = true;
    enable_all(false);
    ShowWindow(item(IdPlay), SW_HIDE);
    SetWindowTextW(item(IdClose), L"Stop");
    SetWindowTextW(item(IdLog), L"");
    std::thread([] { int r = run_install(g_job); PostMessageW(g_wnd, WmDone, r, 0); }).detach();
}

LRESULT CALLBACK wnd_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    int id = LOWORD(w);
    switch (m) {
    case WM_COMMAND:
        if (id >= IdExtraBrowse && id < IdExtraBrowse + kExtraCount) { const Extra &x = game::kExtras[id - IdExtraBrowse]; browse(IdExtra + id - IdExtraBrowse, x.file, false, x.file, x.file); return 0; }
        switch (id) {
        case IdDisc: find_disc(true); break;
#ifdef ULT_SECOND_SOURCE
        case IdSource2Folder: browse(IdSource2, game::kSecondName, true); break;
        case IdSource2Image: browse(IdSource2, game::kSecondName, false, L"Disc images (*.iso, *.cue, *.bin, *.img, *.mdf)", L"*.iso;*.cue;*.bin;*.img;*.mdf"); break;
#endif
        case IdFolder: browse(IdSource, L"A copied disc, a mounted image's drive, or a game folder", true); break;
        case IdImage: browse(IdSource, L"Disc image", false, L"Disc images (*.iso, *.cue, *.bin, *.img)", L"*.iso;*.cue;*.bin;*.img"); break;
        case IdDestBrowse: if (browse(IdDest, L"Folder to install to", true)) SetWindowTextW(item(IdDest), resolve_dest(text_of(IdDest)).c_str()); break;
        case IdDest: if (HIWORD(w) == EN_CHANGE) update_state(); break;
        case IdUpdate: case IdRepair: update_state(); break;
        case IdInstall: if (!g_busy) start(); break;
        case IdPlay: { std::wstring d = text_of(IdDest); ShellExecuteW(h, nullptr, (d + L"\\" + game::kStart).c_str(), nullptr, d.c_str(), SW_SHOWNORMAL); break; }
        case IdClose: case IDCANCEL:
            if (!g_busy) DestroyWindow(h);
            else if (MessageBoxW(h, g_job.o.mode == Mode::New ? L"Stop the install? The files copied so far are removed." : L"Stop? You can finish later by running the installer on the same folder.", game::kTitle, MB_YESNO | MB_ICONQUESTION) == IDYES) g_job.cancel = true;
            break;
        }
        return 0;
    case WmLog: { std::wstring *s = (std::wstring *)l; append_log(*s); delete s; return 0; }
    case WmProgress: SendMessageW(item(IdProgress), PBM_SETPOS, w, 0); return 0;
    case WmDone:
        g_busy = false;
        enable_all(true);
        SetWindowTextW(item(IdClose), L"Close");
        update_state();
        if (w == kDone) ShowWindow(item(IdPlay), SW_SHOW);
        MessageBoxW(h, w == kDone ? L"Finished. Press Play to start the game." : w == kCancelled ? g_job.o.mode == Mode::New ? L"Stopped. Nothing was installed." : L"Stopped. Run the installer on the same folder to finish." : L"The install did not finish. The box shows why.", game::kTitle, w == kDone ? MB_ICONINFORMATION : MB_ICONWARNING);
        return 0;
    case WM_CLOSE: SendMessageW(h, WM_COMMAND, IdClose, 0); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

/* run as administrator by hand: Windows then hides the user's mapped drives */
bool elevated()
{
    HANDLE t;
    TOKEN_ELEVATION_TYPE e = TokenElevationTypeDefault;
    DWORD n;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return false;
    GetTokenInformation(t, TokenElevationType, &e, sizeof e, &n);
    CloseHandle(t);
    return e == TokenElevationTypeFull;
}

int run_window(const Options &o)
{
    INITCOMMONCONTROLSEX ic{ sizeof ic, ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&ic);
    HDC dc = GetDC(nullptr); g_dpi = GetDeviceCaps(dc, LOGPIXELSY); ReleaseDC(nullptr, dc);
    NONCLIENTMETRICSW nm{ sizeof nm };
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof nm, &nm, 0);
    g_font = CreateFontIndirectW(&nm.lfMessageFont);
    nm.lfMessageFont.lfWeight = FW_BOLD;
    nm.lfMessageFont.lfHeight = nm.lfMessageFont.lfHeight * 4 / 3;
    g_bold = CreateFontIndirectW(&nm.lfMessageFont);
    WNDCLASSW wc{};
    wc.lpfnWndProc = wnd_proc; wc.hInstance = GetModuleHandleW(nullptr); wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1); wc.lpszClassName = L"ult_setup"; wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    RegisterClassW(&wc);
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    const int W = 620, H = 416 + 48 * kExtraCount + 48 * kSecondRows + (game::kCdMusic ? 26 : 0);
    RECT r = { 0, 0, S(W), S(H) };
    AdjustWindowRect(&r, style, FALSE);
    g_wnd = CreateWindowW(wc.lpszClassName, (std::wstring(game::kTitle) + L" setup " + app_version()).c_str(), style, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, wc.hInstance, nullptr);
    if (!g_wnd) return 1;
    int y = 12;
    add(L"STATIC", game::kTitle, SS_NOPREFIX, 16, y, 588, 26, 0, g_bold); y += 32;
    add(L"STATIC", L"Your disc, a folder holding the game, or a disc image (.iso, .cue, .bin, .img):", 0, 16, y, 588, 18, 0); y += 20;
    add(L"EDIT", o.source.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, 16, y, 330, 24, IdSource);
    add(L"BUTTON", L"Disc", WS_TABSTOP, 354, y - 1, 78, 26, IdDisc);
    add(L"BUTTON", L"Folder...", WS_TABSTOP, 440, y - 1, 78, 26, IdFolder);
    add(L"BUTTON", L"Image...", WS_TABSTOP, 526, y - 1, 78, 26, IdImage); y += 34;
    wchar_t self[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, self, MAX_PATH * 2);
    std::wstring dir = self;
    dir.resize(dir.find_last_of(L'\\'));
    for (int i = 0; i < kExtraCount; i++) {
        const Extra &x = game::kExtras[i];
        std::wstring p = i < (int)o.extras.size() ? o.extras[i] : L"";
        if (p.empty() && is_file(dir + L"\\" + x.file)) p = dir + L"\\" + x.file;      /* next to the installer */
        add(L"STATIC", x.label, 0, 16, y, 588, 18, 0);
        add(L"EDIT", p.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, 16, y + 18, 502, 24, IdExtra + i);
        add(L"BUTTON", L"Browse...", WS_TABSTOP, 526, y + 17, 78, 26, IdExtraBrowse + i); y += 48;
    }
#ifdef ULT_SECOND_SOURCE
    add(L"STATIC", game::kSecondLabel, 0, 16, y, 588, 18, 0);
    add(L"EDIT", o.source2.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, 16, y + 18, 416, 24, IdSource2);
    add(L"BUTTON", L"Folder...", WS_TABSTOP, 440, y + 17, 78, 26, IdSource2Folder);
    add(L"BUTTON", L"Image...", WS_TABSTOP, 526, y + 17, 78, 26, IdSource2Image); y += 48;
#endif
    add(L"STATIC", L"Install to:", 0, 16, y, 588, 18, 0); y += 20;
    std::wstring dest = !o.dest.empty() ? o.dest : folder_state(dir) == Target::Installed ? dir : std::wstring(L"C:\\Games\\") + game::kTitle;
    add(L"EDIT", dest.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, 16, y, 502, 24, IdDest);
    add(L"BUTTON", L"Browse...", WS_TABSTOP, 526, y - 1, 78, 26, IdDestBrowse); y += 28;
    add(L"STATIC", L"", SS_NOPREFIX | SS_PATHELLIPSIS, 16, y, 588, 18, IdState); y += 20;
    add(L"BUTTON", L"Update our files only", BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, 16, y, 180, 20, IdUpdate);
    add(L"BUTTON", L"Repair: check the game's files too (needs the disc or image)", BS_AUTORADIOBUTTON, 204, y, 400, 20, IdRepair); y += 26;
    CheckRadioButton(g_wnd, IdUpdate, IdRepair, IdUpdate);
    if (game::kCdMusic) { add(L"BUTTON", L"Rip the CD music to FLAC (the game's music plays from these files)", BS_AUTOCHECKBOX | WS_TABSTOP, 16, y, 588, 20, IdMusic); CheckDlgButton(g_wnd, IdMusic, o.music ? BST_CHECKED : BST_UNCHECKED); y += 26; }
    HWND pb = add(PROGRESS_CLASSW, L"", 0, 16, y, 588, 16, IdProgress); y += 24;
    SendMessageW(pb, PBM_SETRANGE32, 0, 1000);
    add(L"EDIT", L"", ES_MULTILINE | ES_READONLY | WS_VSCROLL | ES_AUTOVSCROLL, 16, y, 588, 150, IdLog); y += 160;
    add(L"BUTTON", L"Play", WS_TABSTOP, 318, y, 90, 28, IdPlay);
    ShowWindow(item(IdPlay), SW_HIDE);
    add(L"BUTTON", L"Install", BS_DEFPUSHBUTTON | WS_TABSTOP, 416, y, 90, 28, IdInstall);
    add(L"BUTTON", L"Close", WS_TABSTOP, 514, y, 90, 28, IdClose);
    append_log(L"Everything stays in the folder you choose: no registry entries, no shortcuts. To remove the game, delete the folder.");
    if (elevated()) append_log(L"This installer is running as administrator, so Windows may hide your mapped network drives. Start it normally, or type the \\\\server\\share path.");
    if (o.source.empty()) find_disc(false);
    update_state();
    ShowWindow(g_wnd, SW_SHOWNORMAL);
    g_job.log = [](const std::wstring &s) { PostMessageW(g_wnd, WmLog, 0, (LPARAM)new std::wstring(s)); };
    g_job.progress = [](double d) { PostMessageW(g_wnd, WmProgress, (WPARAM)(d * 1000), 0); };
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) if (!IsDialogMessageW(g_wnd, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return kBadArguments;
    int argc = 0, rc;
    PWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    Options o;
    bool silent = false, update = false;
    o.extras.resize(kExtraCount);
    for (int i = 1; i < argc; i++) {
        std::wstring a = lower(argv[i]);
        auto next = [&] { return i + 1 < argc ? std::wstring(argv[++i]) : std::wstring(); };
        if (a == L"/source") o.source = next();
        else if (a == L"/dest") o.dest = next();
        else if (a == L"/source2") o.source2 = next();
        else if (a == L"/nomusic") o.music = false;
        else if (a == L"/update") update = true;
        else if (a == L"/silent") silent = true;
        else if (a.compare(0, 6, L"/extra") == 0) { int n = _wtoi(a.c_str() + 6); std::wstring v = next(); if (n >= 1 && n <= kExtraCount) o.extras[n - 1] = v; }
    }
    LocalFree(argv);
    if (!silent) rc = run_window(o);
    else if (o.dest.empty() || (o.source.empty() && !update)) rc = kBadArguments;
    else {
        o.dest = resolve_dest(o.dest);
        o.mode = update ? Mode::Update : folder_state(o.dest) == Target::Installed ? Mode::Repair : Mode::New;
        o.music = o.music && game::kCdMusic;
        g_job.o = o;
        rc = run_install(g_job);
    }
    CoUninitialize();
    return rc;
}
