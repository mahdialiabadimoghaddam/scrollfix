/*
 * scrollfix: fixes noisy wheel ticks. Minimizes to the tray.
 * Quit with Ctrl+Alt+Q.
 * Settings are in scrollfix.ini next to the program.
 *
 * gcc scrollfix.c -O2 -mwindows -o scrollfix.exe -luser32 -lgdi32 -lshell32 -lole32 -luuid -lm
 */
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* CONFIG-BEGIN */
static double tau_ms  = 1500;  /* how fast old ticks are forgotten */
static double flip_at = 1.0;   /* opposite score needed to change direction */
static double cap     = 5.0;   /* limit of the score */
static double idle_ms = 600;   /* after this pause, start fresh */
static int replace_noise = 0;  /* 1 = replace noise ticks, 0 = drop them */

#define NOISE_HELP \
    "# Noise ticks: 1 = replace with a correct tick, 0 = ignore them\n"

static void write_config(FILE *f)
{
    fprintf(f,
        "# scrollfix settings. After saving, stop the tool (Ctrl+Alt+Q)\n"
        "# and start it again. Delete this file to restore the defaults.\n\n"
        "# How long old scrolling is remembered, in milliseconds (1 to 60000)\n"
        "tau_ms = %g\n\n"
        "# Higher = harder to change direction (0 to 100, less than cap)\n"
        "flip_at = %g\n\n"
        "# Lower = quicker direction changes, less noise removal (1 to 100)\n"
        "cap = %g\n\n"
        "# Pause in milliseconds after which scrolling starts fresh (0 to 60000)\n"
        "idle_ms = %g\n\n"
        NOISE_HELP
        "replace_noise = %d\n",
        tau_ms, flip_at, cap, idle_ms, replace_noise);
}

/* unknown, unreadable or out-of-range lines keep the default */
static int has_replace_noise;

static void read_config(FILE *f)
{
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char *p = line, key[32];
        double v;
        if (!strncmp(p, "\xEF\xBB\xBF", 3)) p += 3;   /* Notepad BOM */
        if (sscanf(p, " %31[a-z_] = %lf", key, &v) != 2) continue;
        if      (!strcmp(key, "tau_ms")  && v >= 1 && v <= 60000) tau_ms = v;
        else if (!strcmp(key, "flip_at") && v >= 0 && v <= 100)   flip_at = v;
        else if (!strcmp(key, "cap")     && v >= 1 && v <= 100)   cap = v;
        else if (!strcmp(key, "idle_ms") && v >= 0 && v <= 60000) idle_ms = v;
        else if (!strcmp(key, "replace_noise") && (v == 0 || v == 1)) {
            replace_noise = (int)v;
        }
        if (!strcmp(key, "replace_noise")) has_replace_noise = 1;
    }
    if (flip_at >= cap) {        /* direction could never change */
        flip_at = 1.0;
        cap = 5.0;
    }
}
/* CONFIG-END */

/* FILTER-BEGIN */
/* n = ticks of this event (+up, -down). Returns the true direction. */
static int filter(int n, unsigned long gap)
{
    static int dir = 0;
    static double score = 0;

    if (dir == 0 || gap > idle_ms) {
        dir = n > 0 ? 1 : -1;
        score = n;
    } else {
        score = score * exp(-(double)gap / tau_ms) + n;
    }
    if (score > cap)  score = cap;
    if (score < -cap) score = -cap;
    if (score * dir < -flip_at)
        dir = -dir;
    return dir;
}
/* FILTER-END */

/* load scrollfix.ini from the program's folder, or create it */
static void load_config(void)
{
    wchar_t path[MAX_PATH];
    DWORD len = GetModuleFileNameW(NULL, path, MAX_PATH);
    if (!len || len >= MAX_PATH) return;
    wchar_t *slash = wcsrchr(path, L'\\');
    if (!slash || (slash - path) + 16 >= MAX_PATH) return;
    wcscpy(slash + 1, L"scrollfix.ini");

    FILE *f = _wfopen(path, L"r");
    if (f) {
        read_config(f);
        fclose(f);
        f = NULL;
        if (!has_replace_noise && (f = _wfopen(path, L"a")) != NULL)
            fprintf(f, "\n" NOISE_HELP "replace_noise = 0\n");
    } else if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) {
        f = _wfopen(path, L"w");   /* if this fails, defaults are used */
        if (f) write_config(f);
    }
    if (f) fclose(f);
}

#define WM_FIXED_WHEEL (WM_APP + 1)
#define WM_TRAY        (WM_APP + 2)
#define ID_OPEN 1
#define ID_EXIT 2

static DWORD hook_thread_id;
static HANDLE hook_ready;
static int hook_ok;
static volatile LONG seen, corrected;
static NOTIFYICONDATAW tray;
static UINT taskbar_created;
static HFONT font;

static LRESULT CALLBACK mouse_proc(int code, WPARAM wp, LPARAM lp)
{
    if (code == HC_ACTION && wp == WM_MOUSEWHEEL) {
        MSLLHOOKSTRUCT *m = (MSLLHOOKSTRUCT *)lp;
        int delta = GET_WHEEL_DELTA_WPARAM(m->mouseData);

        /* skip injected events and touchpad-style partial ticks */
        if (!(m->flags & LLMHF_INJECTED) && delta && delta % WHEEL_DELTA == 0) {
            static DWORD last = 0;
            DWORD gap = m->time - last;
            last = m->time;
            InterlockedIncrement(&seen);

            int dir = filter(delta / WHEEL_DELTA, gap);
            if ((delta > 0 ? 1 : -1) != dir) {
                int fixed = dir * (delta > 0 ? delta : -delta);
                InterlockedIncrement(&corrected);
                if (replace_noise)
                    PostThreadMessageW(hook_thread_id, WM_FIXED_WHEEL,
                                       (WPARAM)fixed, 0);
                return 1;
            }
        }
    }
    return CallNextHookEx(NULL, code, wp, lp);
}

/* the hook has its own thread, so the window can never delay the mouse */
static DWORD WINAPI hook_thread(LPVOID arg)
{
    MSG msg;
    PeekMessageW(&msg, NULL, 0, 0, PM_NOREMOVE);   /* create the queue */
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    HHOOK hook = SetWindowsHookExW(WH_MOUSE_LL, mouse_proc, (HINSTANCE)arg, 0);
    hook_ok = hook != NULL;
    SetEvent(hook_ready);
    if (!hook) return 1;

    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (msg.message == WM_FIXED_WHEEL) {
            INPUT in = {0};
            in.type = INPUT_MOUSE;
            in.mi.dwFlags = MOUSEEVENTF_WHEEL;
            in.mi.mouseData = (DWORD)(int)msg.wParam;
            SendInput(1, &in, sizeof(in));
        }
    }
    UnhookWindowsHookEx(hook);
    return 0;
}

static int tray_ok;

/* full path of the shortcut in the user's Startup folder */
static int shortcut_path(wchar_t *out)
{
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_STARTUP, NULL, 0, out)))
        return 0;
    if (wcslen(out) + 16 >= MAX_PATH) return 0;
    wcscat(out, L"\\scrollfix.lnk");
    return 1;
}

static int startup_is_set(void)
{
    wchar_t lnk[MAX_PATH];
    return shortcut_path(lnk) &&
           GetFileAttributesW(lnk) != INVALID_FILE_ATTRIBUTES;
}

static int create_shortcut(const wchar_t *lnk)
{
    wchar_t exe[MAX_PATH];
    IShellLinkW *link;
    IPersistFile *file;
    int ok = 0;

    DWORD len = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (!len || len >= MAX_PATH) return 0;
    if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IShellLinkW, (void **)&link)))
        return 0;
    link->lpVtbl->SetPath(link, exe);
    if (SUCCEEDED(link->lpVtbl->QueryInterface(link, &IID_IPersistFile,
                                               (void **)&file))) {
        ok = SUCCEEDED(file->lpVtbl->Save(file, lnk, TRUE));
        file->lpVtbl->Release(file);
    }
    link->lpVtbl->Release(link);
    return ok;
}

static void toggle_startup(HWND h)
{
    wchar_t lnk[MAX_PATH];
    int ok = 0;
    if (shortcut_path(lnk))
        ok = startup_is_set() ? DeleteFileW(lnk) : create_shortcut(lnk);
    if (!ok)
        MessageBoxW(h, L"Could not change the startup setting.",
                    L"scrollfix", MB_OK);
    InvalidateRect(h, NULL, FALSE);
}

static void add_tray_icon(void)
{
    tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    tray_ok = Shell_NotifyIconW(NIM_ADD, &tray);
}

/* notification, so people can find the icon */
static void notify_hidden(void)
{
    tray.uFlags = NIF_INFO;
    wcscpy(tray.szInfoTitle, L"scrollfix is running");
    wcscpy(tray.szInfo, L"Find its icon near the clock (or under the ^ arrow).");
    tray.dwInfoFlags = NIIF_INFO;
    Shell_NotifyIconW(NIM_MODIFY, &tray);
}

/* hide only if there is an icon to bring the window back */
static void hide_to_tray(HWND h)
{
    if (!tray_ok) add_tray_icon();
    if (tray_ok) {
        ShowWindow(h, SW_HIDE);
        notify_hidden();
    } else {
        ShowWindow(h, SW_SHOWMINNOACTIVE);
    }
}

static void show_window(HWND h)
{
    ShowWindow(h, SW_SHOW);
    ShowWindow(h, SW_RESTORE);
    SetForegroundWindow(h);
}

static void paint(HWND h)
{
    PAINTSTRUCT ps;
    RECT r;
    wchar_t text[600];
    HDC dc = BeginPaint(h, &ps);
    GetClientRect(h, &r);
    FillRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
    InflateRect(&r, -12, -12);
    swprintf(text, 600,
        L"scrollfix is running.\n\n"
        L"Wheel events:  %ld\n"
        L"Noise ticks:   %ld\n\n"
        L"tau_ms=%g  flip_at=%g  cap=%g  idle_ms=%g\n"
        L"replace_noise=%d\n\n"
        L"Press [1] to %ls\n\n"
        L"Minimize: hide in the tray\n"
        L"Close (X) or Ctrl+Alt+Q: stop",
        seen, corrected, tau_ms, flip_at, cap, idle_ms, replace_noise,
        startup_is_set() ? L"stop starting with Windows"
                         : L"start with Windows");
    SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(220, 220, 220));
    DrawTextW(dc, text, -1, &r, DT_LEFT | DT_NOPREFIX);
    EndPaint(h, &ps);
}

static LRESULT CALLBACK wnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == taskbar_created && taskbar_created) {   /* Explorer restarted */
        add_tray_icon();
        return 0;
    }
    switch (msg) {
    case WM_PAINT:  paint(h); return 0;
    case WM_TIMER:  if (IsWindowVisible(h)) InvalidateRect(h, NULL, FALSE); return 0;
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_MINIMIZE) { hide_to_tray(h); return 0; }
        break;
    case WM_CHAR:   if (wp == '1') toggle_startup(h); return 0;
    case WM_HOTKEY: DestroyWindow(h); return 0;
    case WM_TRAY:
        if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) {
            show_window(h);
        } else if (lp == WM_RBUTTONUP) {
            POINT pt;
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, ID_OPEN, L"Open");
            AppendMenuW(menu, MF_STRING, ID_EXIT, L"Exit");
            GetCursorPos(&pt);
            SetForegroundWindow(h);   /* so the menu closes properly */
            TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, NULL);
            DestroyMenu(menu);
        }
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == ID_OPEN) show_window(h);
        if (LOWORD(wp) == ID_EXIT) DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        Shell_NotifyIconW(NIM_DELETE, &tray);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    (void)prev; (void)cmd; (void)show;

    CreateMutexW(NULL, TRUE, L"scrollfix");      /* one copy only */
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND old = FindWindowW(L"scrollfix", NULL);
        if (old) show_window(old);
        return 0;
    }

    load_config();
    CoInitialize(NULL);
    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);

    hook_ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE thread = CreateThread(NULL, 0, hook_thread, inst, 0, &hook_thread_id);
    if (thread) WaitForSingleObject(hook_ready, INFINITE);
    if (!thread || !hook_ok) {
        MessageBoxW(NULL, L"Could not install the mouse hook.", L"scrollfix", MB_OK);
        return 1;
    }

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.lpszClassName = L"scrollfix";
    wc.hIcon = LoadIcon(NULL, IDI_INFORMATION);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    RegisterClassW(&wc);

    HDC screen = GetDC(NULL);
    int dpi = GetDeviceCaps(screen, LOGPIXELSY);
    ReleaseDC(NULL, screen);
    font = CreateFontW(-MulDiv(11, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                       DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");

    HWND h = CreateWindowExW(0, wc.lpszClassName, L"scrollfix",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(480, dpi, 96), MulDiv(340, dpi, 96),
        NULL, NULL, inst, NULL);

    taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    tray.cbSize = sizeof(tray);
    tray.hWnd = h;
    tray.uID = 1;
    tray.uCallbackMessage = WM_TRAY;
    tray.hIcon = wc.hIcon;
    wcscpy(tray.szTip, L"scrollfix is running");
    add_tray_icon();

    RegisterHotKey(h, 1, MOD_CONTROL | MOD_ALT, 'Q');
    SetTimer(h, 1, 500, NULL);
    hide_to_tray(h);                  /* always start in the tray */

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    PostThreadMessageW(hook_thread_id, WM_QUIT, 0, 0);
    WaitForSingleObject(thread, 2000);
    return 0;
}
