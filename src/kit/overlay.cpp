/* ult kit: hotkeys, the frame rate display and screenshots. See kit.h. PNG part after ultnfs2se's gl_shot.c. */
#include "kit.h"
#include <wincodec.h>
#include <stdio.h>
#include <algorithm>

namespace kit {

bool Key::pressed()
{
    bool down = (GetAsyncKeyState(vk) & 0x8000) && ctrl == ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0);
    bool fire = down && !was && in_front();
    was = down;
    return fire;
}

void FrameRate::tick()
{
    LARGE_INTEGER now, f;
    QueryPerformanceCounter(&now); QueryPerformanceFrequency(&f);
    if (last_.QuadPart) add(1000.0 * (double)(now.QuadPart - last_.QuadPart) / (double)f.QuadPart);
    last_ = now;
}
void FrameRate::add(double ms)
{
    sum_ += ms; n_++; worst_ = std::max(worst_, ms);
    if (sum_ < 500) return;
    snprintf(text_, sizeof text_, "%.0f fps  %.1f ms  worst %.1f", 1000 * n_ / sum_, sum_ / n_, worst_);
    sum_ = worst_ = 0; n_ = 0;
}

Picture text_picture(const char *text, int height)
{
    Picture p;
    HDC dc = CreateCompatibleDC(nullptr);
    HFONT font = CreateFontA(-std::max(height, 8), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Segoe UI");
    HGDIOBJ of = SelectObject(dc, font);
    SIZE z = {};
    GetTextExtentPoint32A(dc, text, lstrlenA(text), &z);
    const int e = std::max(1, height / 14), w = z.cx + 2 * e + 2, h = z.cy + 2 * e;      /* e: the dark edge */
    BITMAPINFO bi = {};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0 };
    unsigned char *px = nullptr;
    HBITMAP bm = z.cx ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&px, nullptr, 0) : nullptr;
    if (bm) {
        HGDIOBJ ob = SelectObject(dc, bm);
        SetTextColor(dc, RGB(255, 255, 255)); SetBkMode(dc, TRANSPARENT);
        TextOutA(dc, e + 1, e, text, lstrlenA(text));
        GdiFlush();
        p.w = w; p.h = h; p.rgba.resize((size_t)w * h * 4);
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
            unsigned char in = px[(y * w + x) * 4 + 1], edge = 0, *o = &p.rgba[(size_t)(y * w + x) * 4];
            for (int j = std::max(0, y - e); j <= std::min(h - 1, y + e); j++)
                for (int i = std::max(0, x - e); i <= std::min(w - 1, x + e); i++) edge = std::max(edge, px[(j * w + i) * 4 + 1]);
            o[0] = o[1] = o[2] = in; o[3] = edge;
        }
        SelectObject(dc, ob); DeleteObject(bm);
    }
    SelectObject(dc, of); DeleteObject(font); DeleteDC(dc);
    return p;
}

namespace {
struct Shot { int w, h; std::vector<unsigned char> bgr; std::wstring path; HMODULE self; };
void save(Shot &s)
{
    IWICImagingFactory *f = nullptr; IWICStream *st = nullptr; IWICBitmapEncoder *en = nullptr;
    IWICBitmapFrameEncode *fr = nullptr; IPropertyBag2 *pb = nullptr;
    WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR;
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void **)&f);
    if (SUCCEEDED(hr)) hr = f->CreateStream(&st);
    if (SUCCEEDED(hr)) hr = st->InitializeFromFilename(s.path.c_str(), GENERIC_WRITE);
    if (SUCCEEDED(hr)) hr = f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &en);
    if (SUCCEEDED(hr)) hr = en->Initialize(st, WICBitmapEncoderNoCache);
    if (SUCCEEDED(hr)) hr = en->CreateNewFrame(&fr, &pb);
    if (SUCCEEDED(hr)) hr = fr->Initialize(pb);
    if (SUCCEEDED(hr)) hr = fr->SetSize(s.w, s.h);
    if (SUCCEEDED(hr)) hr = fr->SetPixelFormat(&pf);
    if (SUCCEEDED(hr)) hr = fr->WritePixels(s.h, s.w * 3, (UINT)s.bgr.size(), s.bgr.data());
    if (SUCCEEDED(hr)) hr = fr->Commit();
    if (SUCCEEDED(hr)) hr = en->Commit();
    if (pb) pb->Release();
    if (fr) fr->Release();
    if (en) en->Release();
    if (st) st->Release();
    if (f) f->Release();
    if (SUCCEEDED(co)) CoUninitialize();
    log("screenshot: %s (0x%08lx)", SUCCEEDED(hr) ? "saved" : "FAILED", (unsigned long)hr);
}
DWORD WINAPI save_thread(void *a)
{
    HMODULE self = ((Shot *)a)->self;
    save(*(Shot *)a);
    delete (Shot *)a;
    FreeLibraryAndExitThread(self, 0);
}
}

bool screenshot(const std::wstring &dir, const std::wstring &name, const void *pixels, int w, int h, int pitch, bool bgra)
{
    if (!pixels || w <= 0 || h <= 0 || pitch < w * 4) return false;
    SYSTEMTIME t; GetLocalTime(&t);
    wchar_t d[64];
    swprintf(d, 64, L"_%04d-%02d-%02d_%02d-%02d-%02d-%03d.png", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    CreateDirectoryW((dir + L"\\screenshots").c_str(), nullptr);
    Shot *s = new Shot{ w, h, std::vector<unsigned char>((size_t)w * h * 3), dir + L"\\screenshots\\" + name + d, nullptr };
    const int r = bgra ? 2 : 0;
    for (int y = 0; y < h; y++) {
        const unsigned char *in = (const unsigned char *)pixels + (size_t)y * pitch;
        unsigned char *o = &s->bgr[(size_t)y * w * 3];
        for (int x = 0; x < w; x++, in += 4, o += 3) { o[0] = in[2 - r]; o[1] = in[1]; o[2] = in[r]; }
    }
    /* our DLL stays loaded until the file is written */
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)(void *)&save_thread, &s->self);
    HANDLE th = CreateThread(nullptr, 0, save_thread, s, 0, nullptr);
    if (!th) { FreeLibrary(s->self); delete s; return false; }
    CloseHandle(th);
    return true;
}
}
