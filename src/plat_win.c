/* A window on Windows, for trying the screen on a PC. */
#include <winsock2.h>
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"

static screen_t scr;
static touch_cb on_touch;
static HWND win;
static uint32_t *px;
static bool quit, dark;

unsigned plat_ms(void) { return (unsigned)GetTickCount64(); }
bool plat_quit(void) { return quit; }
void plat_close(void) { plat_run_stop(); }

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    int x = (short)LOWORD(l), y = (short)HIWORD(l);
    switch (m) {
    case WM_LBUTTONDOWN: SetCapture(h); on_touch(x, y, true); return 0;
    case WM_MOUSEMOVE: if (w & MK_LBUTTON) on_touch(x, y, true); return 0;
    case WM_LBUTTONUP: ReleaseCapture(); on_touch(x, y, false); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        BITMAPINFO bi = {.bmiHeader = {sizeof(BITMAPINFOHEADER), scr.w, -scr.h, 1, 32, BI_RGB, 0, 0, 0, 0, 0}};
        if (dark) PatBlt(dc, 0, 0, scr.w, scr.h, BLACKNESS);
        else SetDIBitsToDevice(dc, 0, 0, (DWORD)scr.w, (DWORD)scr.h, 0, 0, 0, (UINT)scr.h, px, &bi, DIB_RGB_COLORS);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_DESTROY: quit = true; return 0;
    }
    return DefWindowProc(h, m, w, l);
}

const char *plat_init(const conf_t *c, screen_t *s, touch_cb cb)
{
    on_touch = cb;
    scr = (screen_t){c->win_w, c->win_h, false, false};
    px = calloc((size_t)(scr.w * scr.h), 4);
    SetProcessDPIAware();
    WNDCLASS wc = {.lpfnWndProc = proc, .hInstance = GetModuleHandle(NULL), .lpszClassName = "SSK Screen",
                   .hCursor = LoadCursor(NULL, IDC_ARROW)};
    RegisterClass(&wc);
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT r = {0, 0, scr.w, scr.h};
    AdjustWindowRect(&r, style, FALSE);
    win = CreateWindow("SSK Screen", "SSK Screen", style | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT,
                       r.right - r.left, r.bottom - r.top, NULL, NULL, wc.hInstance, NULL);
    if (!win) return "can't open a window";
    *s = scr;
    return NULL;
}

void plat_flush(int x, int y, int w, int h, const uint8_t *p, int stride)
{
    for (int r = 0; r < h; r++) memcpy(px + (y + r) * scr.w + x, p + r * stride, (size_t)w * 4);
    RECT rc = {x, y, x + w, y + h};
    InvalidateRect(win, &rc, FALSE);
}

void plat_blank(bool off) { dark = off; InvalidateRect(win, NULL, FALSE); }

/* -- helper programs: only the pretend nmcli of try-it.cmd, whose output fits in the pipe */

static struct { HANDLE proc, out; ULONGLONG until; run_cb done; } run;

bool plat_run(const char *const argv[], const char *input, unsigned limit_ms, enough_cb enough, run_cb done)
{
    (void)enough; /* the pretend nmcli never asks twice */
    char line[4000] = "";
    size_t k = 0;
    if (run.proc) return false;
    for (int i = 0; argv[i]; i++) {
        if (k + 2 * strlen(argv[i]) + 8 > sizeof line) return false;
        if (i) line[k++] = ' ';
        line[k++] = '"';
        for (const char *c = argv[i]; *c; c++) { if (*c == '"' || (*c == '\\' && (!c[1] || c[1] == '"'))) line[k++] = '\\'; line[k++] = *c; }
        line[k++] = '"';
    }
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE in_r, in_w, out_r, out_w;
    if (!CreatePipe(&in_r, &in_w, &sa, 0)) return false;
    if (!CreatePipe(&out_r, &out_w, &sa, 65536)) { CloseHandle(in_r); CloseHandle(in_w); return false; }
    SetHandleInformation(in_w, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
    DWORD n;
    if (input) WriteFile(in_w, input, (DWORD)strlen(input), &n, NULL);
    CloseHandle(in_w);
    STARTUPINFO si = {.cb = sizeof si, .dwFlags = STARTF_USESTDHANDLES, .hStdInput = in_r, .hStdOutput = out_w, .hStdError = out_w};
    PROCESS_INFORMATION pi;
    BOOL ok = CreateProcess(NULL, line, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(in_r);
    CloseHandle(out_w);
    if (!ok) { CloseHandle(out_r); return false; }
    CloseHandle(pi.hThread);
    run.proc = pi.hProcess;
    run.out = out_r;
    run.until = GetTickCount64() + limit_ms;
    run.done = done;
    return true;
}

void plat_run_stop(void)
{
    if (!run.proc) return;
    TerminateProcess(run.proc, 1);
    CloseHandle(run.proc);
    CloseHandle(run.out);
    run.proc = NULL;
}

static void run_service(void)
{
    bool over = WaitForSingleObject(run.proc, 0) == WAIT_OBJECT_0;
    if (!over && GetTickCount64() < run.until) return;
    static char out[65536];
    DWORD n = 0, st = 1, len = 0;
    if (over) {
        while (len < sizeof out - 1 && ReadFile(run.out, out + len, sizeof out - 1 - len, &n, NULL) && n) len += n;
        GetExitCodeProcess(run.proc, &st);
    }
    out[len] = 0;
    char *w = out;
    for (char *r = out; *r; r++) if (*r != '\r') *w++ = *r;
    *w = 0;
    plat_run_stop();
    run.done(over ? (int)st : PLAT_TIMEOUT, out);
}

void plat_wait(int sock, bool want_write, int ms)
{
    WSAEVENT ev = WSA_INVALID_EVENT;
    HANDLE all[2];
    DWORD n = 0, k = 0;
    if (sock != -1) {
        ev = WSACreateEvent();
        WSAEventSelect((SOCKET)sock, ev, FD_READ | FD_CLOSE | (want_write ? FD_WRITE | FD_CONNECT : 0));
        n = 1;
        all[k++] = ev;
    }
    if (run.proc) { all[k++] = run.proc; if (ms < 0 || ms > 1000) ms = 1000; }
    MsgWaitForMultipleObjects(k, all, FALSE, ms < 0 ? INFINITE : (DWORD)ms, QS_ALLINPUT);
    if (n) { WSAEventSelect((SOCKET)sock, NULL, 0); WSACloseEvent(ev); }
    if (run.proc) run_service();
    for (MSG m; PeekMessage(&m, NULL, 0, 0, PM_REMOVE);) { TranslateMessage(&m); DispatchMessage(&m); }
}
