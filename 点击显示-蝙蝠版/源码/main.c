/* touch stats */
/* 绯红夜想 · 原生 C 版（单进程 Win32 + GDI+ 预渲染精灵 + 动态包围盒透明分层窗口）
 * 无 Electron / 无 Chromium / 无网页套壳；空闲时不渲染、释放位图，常驻内存极低。
 */
#include "native.h"
#include <mmsystem.h>
#include <wchar.h>

void selftest_tick(void);

#define WM_TRAY_CB (WM_APP + 1)
#define TIMER_ANIM 1
#define IDM_ENABLE 101
#define IDM_CLEAR 102
#define IDM_STARTUP 103
#define IDM_HELP 104
#define IDM_EXIT 105
#define RUN_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define RUN_NAME L"ScarletFateTray"

static HINSTANCE g_inst = NULL;
static HWND g_hwnd = NULL;
static HHOOK g_hook = NULL;
static NOTIFYICONDATAW g_nid;
static int g_trayAdded = 0;
static HICON g_icon = NULL;
static int g_enabled = 1;
static int g_quitting = 0;

static wchar_t g_exeDir[MAX_PATH];
static wchar_t g_exePath[MAX_PATH];
static wchar_t g_logPath[MAX_PATH];
static int g_logOn = 0;

/* 动画 / 分层窗口 */
static int g_animOn = 0;
static LARGE_INTEGER g_qpf, g_lastQpc;
static HDC g_screenDC = NULL;
static HDC g_frameDC = NULL;
static HBITMAP g_frameBmp = NULL;
static HGDIOBJ g_frameOld = NULL;
static Surf g_frame, g_add;
static int g_bw = 0, g_bh = 0;
static int g_shown = 0;

/* 自测模式（仅开发验证用） */
static int g_stMode = 0;
static int g_stStage = 0;
static DWORD g_stT0 = 0;
static wchar_t g_stDir[MAX_PATH];
static float g_stPX = 0, g_stPY = 0;

static void logln(const char *s) {
    if (!g_logOn) return;
    FILE *f = _wfopen(g_logPath, L"ab");
    if (f) { fprintf(f, "%s\n", s); fclose(f); }
}

static void get_exe_paths(void) {
    DWORD n = GetModuleFileNameW(NULL, g_exePath, MAX_PATH);
    wchar_t *p;
    if (n == 0) { g_exePath[0] = 0; }
    wcscpy(g_exeDir, g_exePath);
    p = wcsrchr(g_exeDir, L'\\');
    if (p) *p = 0;
}

static void get_env_w(const wchar_t *name, wchar_t *out, int cap) {
    DWORD n = GetEnvironmentVariableW(name, out, cap);
    if (n == 0 || n >= (DWORD)cap) out[0] = 0;
}

static int env_exists(const wchar_t *name) {
    wchar_t b[8];
    DWORD n = GetEnvironmentVariableW(name, b, 8);
    return n > 0;
}

/* ------------------------------------------------------------------ */
/* DPI / 虚拟桌面                                                      */
/* ------------------------------------------------------------------ */
static void update_metrics(void) {
    VX = GetSystemMetrics(SM_XVIRTUALSCREEN);
    VY = GetSystemMetrics(SM_YVIRTUALSCREEN);
    VW = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    VH = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (VW < 1) VW = 1920;
    if (VH < 1) VH = 1080;
    {
        typedef UINT (WINAPI *PFN_GetDpiForSystem)(void);
        static PFN_GetDpiForSystem pfn = NULL;
        static int init = 0;
        if (!init) {
            init = 1;
            pfn = (PFN_GetDpiForSystem)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForSystem");
        }
        if (pfn) {
            UINT dpi = pfn();
            if (dpi >= 48) UIS = dpi / 96.0f;
        } else {
            HDC dc = GetDC(NULL);
            int dpi = GetDeviceCaps(dc, LOGPIXELSX);
            ReleaseDC(NULL, dc);
            if (dpi >= 48) UIS = dpi / 96.0f;
        }
        if (UIS < 1.0f) UIS = 1.0f;
        if (UIS > 3.0f) UIS = 3.0f;
    }
}

/* ------------------------------------------------------------------ */
/* 开机自启（HKCU Run）                                                */
/* ------------------------------------------------------------------ */
static int autostart_enabled(void) {
    HKEY k;
    DWORD type = 0, cb = 0;
    int ok = 0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_QUERY_VALUE, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExW(k, RUN_NAME, NULL, &type, NULL, &cb) == ERROR_SUCCESS && cb > 2) ok = 1;
        RegCloseKey(k);
    }
    return ok;
}

static void set_autostart(int on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) != ERROR_SUCCESS) return;
    if (on) {
        wchar_t val[MAX_PATH + 4];
        _snwprintf(val, MAX_PATH + 4, L"\"%ls\"", g_exePath);
        val[MAX_PATH + 3] = 0;
        RegSetValueExW(k, RUN_NAME, 0, REG_SZ, (const BYTE *)val, (DWORD)((wcslen(val) + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, RUN_NAME);
    }
    RegCloseKey(k);
}

/* ------------------------------------------------------------------ */
/* 分层窗口与渲染                                                      */
/* ------------------------------------------------------------------ */
static void release_backbuffers(void) {
    if (g_frameDC) {
        if (g_frameOld) SelectObject(g_frameDC, g_frameOld);
        DeleteDC(g_frameDC);
        g_frameDC = NULL; g_frameOld = NULL;
    }
    if (g_frameBmp) { DeleteObject(g_frameBmp); g_frameBmp = NULL; }
    if (g_screenDC) { ReleaseDC(NULL, g_screenDC); g_screenDC = NULL; }
    surf_free(&g_add);
    memset(&g_frame, 0, sizeof(g_frame));
    g_bw = g_bh = 0;
}

static int ensure_backbuffers(int w, int h) {
    BITMAPINFO bi;
    if (g_bw == w && g_bh == h && g_frameDC && g_frame.px) return 1;
    release_backbuffers();
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    g_screenDC = GetDC(NULL);
    if (!g_screenDC) return 0;
    g_frameDC = CreateCompatibleDC(g_screenDC);
    g_frameBmp = CreateDIBSection(g_screenDC, &bi, DIB_RGB_COLORS, (void **)&g_frame.px, NULL, 0);
    if (!g_frameDC || !g_frameBmp || !g_frame.px) { release_backbuffers(); return 0; }
    g_frameOld = SelectObject(g_frameDC, g_frameBmp);
    g_frame.w = w; g_frame.h = h;
    g_add = surf_new(w, h);
    g_bw = w; g_bh = h;
    return g_add.px != NULL;
}

static void stop_anim(void) {
    if (!g_animOn) { return; }
    g_animOn = 0;
    KillTimer(g_hwnd, TIMER_ANIM);
    timeEndPeriod(1);
    if (g_shown) { ShowWindow(g_hwnd, SW_HIDE); g_shown = 0; }
    release_backbuffers();
    /* 空闲立即回收工作集：精灵页换出，任务管理器内存降到最低 */
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

static void start_anim(void) {
    if (g_animOn) return;
    g_animOn = 1;
    g_lastQpc.QuadPart = 0;
    timeBeginPeriod(1);
    SetTimer(g_hwnd, TIMER_ANIM, 15, NULL);
}

static void render_frame(void) {
    float minx, miny, maxx, maxy;
    int x0, y0, x1, y1, w, h;
    POINT dst, src;
    SIZE sz;
    BLENDFUNCTION bf;
    if (!fx_active()) return;
    fx_bounds(&minx, &miny, &maxx, &maxy);
    x0 = (int)floorf(minx) - 14; y0 = (int)floorf(miny) - 14;
    x1 = (int)ceilf(maxx) + 14; y1 = (int)ceilf(maxy) + 14;
    if (x0 < VX) x0 = VX;
    if (y0 < VY) y0 = VY;
    if (x1 > VX + VW) x1 = VX + VW;
    if (y1 > VY + VH) y1 = VY + VH;
    w = x1 - x0; h = y1 - y0;
    if (w < 1 || h < 1) return;
    if (w > VW + 2 || h > VH + 2) return;
    if (!ensure_backbuffers(w, h)) return;
    fx_render(&g_frame, &g_add, x0, y0);
    if (!g_shown) { ShowWindow(g_hwnd, SW_SHOWNOACTIVATE); g_shown = 1; }
    memset(&bf, 0, sizeof(bf));
    bf.BlendOp = AC_SRC_OVER;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;
    dst.x = x0; dst.y = y0;
    src.x = 0; src.y = 0;
    sz.cx = w; sz.cy = h;
    UpdateLayeredWindow(g_hwnd, NULL, &dst, &sz, g_frameDC, &src, 0, &bf, ULW_ALPHA);
}

static void on_timer(void) {
    LARGE_INTEGER now;
    double dt;
    QueryPerformanceCounter(&now);
    if (g_lastQpc.QuadPart == 0) dt = 1.0 / 60.0;
    else dt = (double)(now.QuadPart - g_lastQpc.QuadPart) / (double)g_qpf.QuadPart;
    g_lastQpc = now;
    if (dt < 0.004) dt = 0.004;
    if (dt > 0.05) dt = 0.05;
    if (g_enabled && g_stMode) selftest_tick();
    if (g_enabled) {
        if (!g_stMode) {
            POINT cp;
            if (GetCursorPos(&cp)) fx_cursor((float)cp.x, (float)cp.y);
        }
        fx_step((float)dt);
        if (fx_active()) render_frame();
        else if (!g_stMode) stop_anim();
    }
}

/* ------------------------------------------------------------------ */
/* 鼠标钩子（同进程同线程 WH_MOUSE_LL，只监听不拦截）                    */
/* ------------------------------------------------------------------ */
static void on_button(int btn, int down, float x, float y) {
    /* btn: 0 左 1 右 2 中 */
    char buf[96];
    const char *bn = btn == 0 ? "left" : btn == 1 ? "right" : "middle";
    _snprintf(buf, sizeof(buf), "button %s %s", bn, down ? "down" : "up");
    logln(buf);
    if (!g_enabled) return;
    fx_cursor(x, y);
    if (btn == 1) {
        if (down) { fx_right(x, y); start_anim(); }
    } else if (btn == 0) {
        if (down) { fx_left(x, y); start_anim(); }
    } else {
        if (down) { fx_middle_down(x, y); start_anim(); }
        else { fx_middle_up(x, y, 1); if (fx_active()) start_anim(); }
    }
}

static LRESULT CALLBACK mouse_hook_proc(int nCode, WPARAM wp, LPARAM lp) {
    if (nCode >= 0) {
        if (wp == WM_LBUTTONDOWN || wp == WM_LBUTTONUP || wp == WM_RBUTTONDOWN || wp == WM_RBUTTONUP || wp == WM_MBUTTONDOWN || wp == WM_MBUTTONUP) {
            const MSLLHOOKSTRUCT *ms = (const MSLLHOOKSTRUCT *)lp;
            if (!g_stMode) {
                int btn = (wp == WM_LBUTTONDOWN || wp == WM_LBUTTONUP) ? 0 : (wp == WM_RBUTTONDOWN || wp == WM_RBUTTONUP) ? 1 : 2;
                int down = (wp == WM_LBUTTONDOWN || wp == WM_RBUTTONDOWN || wp == WM_MBUTTONDOWN) ? 1 : 0;
                on_button(btn, down, (float)ms->pt.x, (float)ms->pt.y);
            }
        }
    }
    return CallNextHookEx(NULL, nCode, wp, lp);
}

/* ------------------------------------------------------------------ */
/* 托盘                                                                */
/* ------------------------------------------------------------------ */
static void tray_add(void) {
    memset(&g_nid, 0, sizeof(g_nid));
    g_nid.cbSize = sizeof(NOTIFYICONDATAW);
    g_nid.hWnd = g_hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY_CB;
    g_nid.hIcon = g_icon ? g_icon : LoadIcon(NULL, IDI_APPLICATION);
    wcscpy(g_nid.szTip, L"点击显示-蝙蝠版");
    if (Shell_NotifyIconW(NIM_ADD, &g_nid)) g_trayAdded = 1;
}

static void tray_remove(void) {
    if (g_trayAdded) { Shell_NotifyIconW(NIM_DELETE, &g_nid); g_trayAdded = 0; }
}

static void show_help(void) {
    MessageBoxW(NULL,
        L"点击显示-蝙蝠版（原生 C 版）\n\n"
        L"· 左键：哥特命运阵 + 猩红弹幕 + 小蝙蝠群 + 玫瑰瓣\n"
        L"· 右键：红雾巨蝠 + 玫瑰瓣 + 星火\n"
        L"· 中键：按住蓄力，约 0.12 秒后进入瞄准，松手射出冈格尼尔；\n"
        L"  短按则随机角度发射\n\n"
        L"托盘菜单：启用/关闭特效、清空画面、开机自启、退出\n"
        L"特效点击穿透，不影响正常鼠标操作。",
        L"操作说明", MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
}

static void do_clear(void) {
    fx_clear();
    stop_anim();
}

static void do_exit(void) {
    g_quitting = 1;
    PostQuitMessage(0);
}

static void show_tray_menu(void) {
    POINT pt;
    HMENU m = CreatePopupMenu();
    int cmd;
    GetCursorPos(&pt);
    AppendMenuW(m, MF_STRING | (g_enabled ? MF_CHECKED : 0), IDM_ENABLE, L"启用鼠标特效");
    AppendMenuW(m, MF_STRING, IDM_CLEAR, L"清空画面");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING | (autostart_enabled() ? MF_CHECKED : 0), IDM_STARTUP, L"开机自启");
    AppendMenuW(m, MF_STRING, IDM_HELP, L"操作说明");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDM_EXIT, L"退出");
    SetForegroundWindow(g_hwnd);
    cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, g_hwnd, NULL);
    PostMessage(g_hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);
    switch (cmd) {
        case IDM_ENABLE:
            g_enabled = !g_enabled;
            if (!g_enabled) do_clear();
            break;
        case IDM_CLEAR:
            do_clear();
            break;
        case IDM_STARTUP:
            set_autostart(!autostart_enabled());
            break;
        case IDM_HELP:
            show_help();
            break;
        case IDM_EXIT:
            do_exit();
            break;
        default:
            break;
    }
}

/* ------------------------------------------------------------------ */
/* 自测：脚本化触发 + 桌面截屏（BMP），仅当环境变量 SCARLET_SELFTEST 存在 */
/* ------------------------------------------------------------------ */
static void st_shot(const char *name) {
    int w = VW, h = VH, y;
    HDC sdc, mdc;
    BITMAPINFO bi;
    unsigned char *bits = NULL;
    HBITMAP bmp;
    HGDIOBJ old;
    BITMAPFILEHEADER fh;
    BITMAPINFOHEADER ih;
    wchar_t path[MAX_PATH];
    FILE *f;
    char line[160];
    if (!g_stDir[0]) return;
    sdc = GetDC(NULL);
    mdc = CreateCompatibleDC(sdc);
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    bmp = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    old = SelectObject(mdc, bmp);
    BitBlt(mdc, 0, 0, w, h, sdc, VX, VY, SRCCOPY | CAPTUREBLT);
    GdiFlush();
    _snwprintf(path, MAX_PATH, L"%ls\\%hs.bmp", g_stDir, name);
    path[MAX_PATH - 1] = 0;
    f = _wfopen(path, L"wb");
    if (f) {
        memset(&fh, 0, sizeof(fh));
        memset(&ih, 0, sizeof(ih));
        fh.bfType = 0x4D42;
        fh.bfOffBits = sizeof(fh) + sizeof(ih);
        fh.bfSize = fh.bfOffBits + (DWORD)w * (DWORD)h * 4;
        ih.biSize = sizeof(ih);
        ih.biWidth = w;
        ih.biHeight = h;
        ih.biPlanes = 1;
        ih.biBitCount = 32;
        ih.biCompression = BI_RGB;
        ih.biSizeImage = (DWORD)w * (DWORD)h * 4;
        fwrite(&fh, sizeof(fh), 1, f);
        fwrite(&ih, sizeof(ih), 1, f);
        for (y = h - 1; y >= 0; y--) fwrite(bits + (size_t)y * w * 4, 1, (size_t)w * 4, f);
        fclose(f);
        _snprintf(line, sizeof(line), "selftest shot %s", name);
        logln(line);
    }
    SelectObject(mdc, old);
    DeleteObject(bmp);
    DeleteDC(mdc);
    ReleaseDC(NULL, sdc);
}

void selftest_tick(void) {
    DWORD now = GetTickCount();
    float u = UIS;
    float cx = VX + VW * 0.5f, cy = VY + VH * 0.5f;
    if (g_stStage == 0) {
        if (g_stT0 == 0) g_stT0 = now;
        if (now - g_stT0 >= 800) {
            st_shot("01-idle");
            fx_left(cx - 180 * u, cy - 20 * u);
            start_anim();
            g_stT0 = now; g_stStage = 1;
        }
        return;
    }
    switch (g_stStage) {
        case 1:
            if (now - g_stT0 >= 420) { st_shot("02-left"); fx_right(cx + 200 * u, cy + 10 * u); g_stT0 = now; g_stStage = 2; }
            break;
        case 2:
            if (now - g_stT0 >= 380) { st_shot("03-right"); fx_middle_down(cx + 10 * u, cy + 30 * u); g_stPX = cx + 190 * u; g_stPY = cy - 130 * u; fx_cursor(g_stPX, g_stPY); g_stT0 = now; g_stStage = 3; }
            break;
        case 3:
            if (now - g_stT0 >= 420) { st_shot("04-aim"); fx_middle_up(g_stPX, g_stPY, 1); g_stT0 = now; g_stStage = 4; }
            break;
        case 4:
            if (now - g_stT0 >= 260) { st_shot("05-spear"); g_stT0 = now; g_stStage = 5; }
            break;
        case 5:
            if (now - g_stT0 >= 1500) { fx_left(cx - 40 * u, cy + 50 * u); g_stT0 = now; g_stStage = 6; }
            break;
        case 6:
            if (now - g_stT0 >= 300) { st_shot("06-left-again"); g_stT0 = now; g_stStage = 7; }
            break;
        case 7:
            if (now - g_stT0 >= 400) { logln("selftest done"); g_stStage = 8; g_quitting = 1; PostQuitMessage(0); }
            break;
        default:
            break;
    }
}

/* ------------------------------------------------------------------ */
static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_TIMER:
            if (wp == TIMER_ANIM) { on_timer(); return 0; }
            break;
        case WM_TRAY_CB:
            if (lp == WM_LBUTTONUP || lp == WM_RBUTTONUP) show_tray_menu();
            return 0;
        case WM_DISPLAYCHANGE:
            update_metrics();
            return 0;
        case WM_NCHITTEST:
            return HTTRANSPARENT;
        case WM_DESTROY:
            g_quitting = 1;
            stop_anim();
            tray_remove();
            if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = NULL; }
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show) {
    WNDCLASSEXW wc;
    GdiplusStartupInput si;
    ULONG_PTR gdipTok = 0;
    MSG msg;
    HANDLE mutex;
    (void)prev; (void)cmdline; (void)show;
    g_inst = inst;

    /* 单实例 */
    mutex = CreateMutexW(NULL, TRUE, L"ScarletFateNativeSingleInstance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        return 0;
    }

    get_exe_paths();
    {
        wchar_t tmp[MAX_PATH];
        get_env_w(L"SCARLET_LOG", g_logPath, MAX_PATH);
        g_logOn = g_logPath[0] != 0;
        if (g_logOn) { FILE *f = _wfopen(g_logPath, L"wb"); if (f) fclose(f); }
        get_env_w(L"SCARLET_SHOT_DIR", g_stDir, MAX_PATH);
        g_stMode = env_exists(L"SCARLET_SELFTEST");
        (void)tmp;
    }

    /* DPI 感知（Per-Monitor V2 优先） */
    {
        typedef BOOL (WINAPI *PFN_SetCtx)(HANDLE);
        HMODULE u32 = GetModuleHandleW(L"user32.dll");
        PFN_SetCtx pctx = (PFN_SetCtx)(void *)GetProcAddress(u32, "SetProcessDpiAwarenessContext");
        if (pctx) {
            if (!pctx((HANDLE)(intptr_t)-4)) { /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 */
                SetProcessDPIAware();
            }
        } else {
            SetProcessDPIAware();
        }
    }
    update_metrics();

    si.GdiplusVersion = 1;
    si.DebugEventCallback = NULL;
    si.SuppressBackgroundThread = FALSE;
    si.SuppressExternalCodecs = FALSE;
    if (GdiplusStartup(&gdipTok, &si, NULL) != Ok) return 1;

    srand((unsigned)GetTickCount());
    sprites_init();     /* 启动时一次性预渲染全部精灵 */
    fx_init();
    QueryPerformanceFrequency(&g_qpf);

    /* 托盘图标 */
    {
        wchar_t ico[MAX_PATH];
        _snwprintf(ico, MAX_PATH, L"%ls\\assets\\icon.ico", g_exeDir);
        ico[MAX_PATH - 1] = 0;
        g_icon = (HICON)LoadImageW(NULL, ico, IMAGE_ICON, 32, 32, LR_LOADFROMFILE);
        if (!g_icon) g_icon = (HICON)LoadImageW(NULL, ico, IMAGE_ICON, 16, 16, LR_LOADFROMFILE);
        if (!g_icon) g_icon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    }

    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = NULL;
    wc.lpszClassName = L"ScarletFateNativeOverlay";
    wc.hbrBackground = NULL;
    RegisterClassExW(&wc);

    g_hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        L"ScarletFateNativeOverlay", L"点击显示-蝙蝠版", WS_POPUP,
        0, 0, 1, 1, NULL, NULL, inst, NULL);
    if (!g_hwnd) return 1;

    tray_add();
    if (!autostart_enabled()) set_autostart(1); /* 首次运行默认开启开机自启 */

    g_hook = SetWindowsHookExW(WH_MOUSE_LL, mouse_hook_proc, GetModuleHandleW(NULL), 0);
    logln("app ready native");
    if (g_hook) logln("hook ready");
    /* 启动预渲染完即把精灵工作集换出，空闲内存压到最低；点击时自动换入 */
    if (!g_stMode) SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);

    if (g_stMode) {
        g_animOn = 1;
        timeBeginPeriod(1);
        SetTimer(g_hwnd, TIMER_ANIM, 15, NULL);
    }

    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    stop_anim();
    if (g_hook) UnhookWindowsHookEx(g_hook);
    tray_remove();
    if (g_icon) DestroyIcon(g_icon);
    sprites_free();
    GdiplusShutdown(gdipTok);
    if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
    logln("exit");
    return 0;
}