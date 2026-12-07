/*
 * 試験版だけの操作口（build.bat test）
 *  - 窓表示: GetSystemMetrics の画面の大きさを 1024x768 に、最上位の窓に枠と固有のタイトル「SMACJP-TEST <pid>」を付ける
 *  - SMACJP\cmd.txt に書いた命令を実行して消す:
 *      mouse x y / click x y [r] / dclick x y / key <vk16進> [回数] / char <文字列> / wait ms
 *  - マウスの位置と押下はゲームが GetCursorPos・GetAsyncKeyState で読むので、ここで偽る
 */
static HWND g_main;
static POINT g_fake = { 512, 384 };
static int g_fake_lb, g_fake_rb, g_fake_mod;
static int g_scr_w = 1024, g_scr_h = 768;
static void fit_window(HWND h);

typedef int(WINAPI *GetSystemMetrics_t)(int);
typedef HWND(WINAPI *CreateWindowExA_t)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
typedef BOOL(WINAPI *GetCursorPos_t)(LPPOINT);
typedef SHORT(WINAPI *GetAsyncKeyState_t)(int);
typedef BOOL(WINAPI *SetCursorPos_t)(int, int);
typedef BOOL(WINAPI *MoveWindow_t)(HWND, int, int, int, int, BOOL);
static GetSystemMetrics_t r_GetSystemMetrics;
static CreateWindowExA_t r_CreateWindowExA;
static GetCursorPos_t r_GetCursorPos;
static GetAsyncKeyState_t r_GetAsyncKeyState, r_GetKeyState;
static SetCursorPos_t r_SetCursorPos;
static MoveWindow_t r_MoveWindow;
typedef BOOL(WINAPI *ShowWindow_t)(HWND, int);
static ShowWindow_t r_ShowWindow;
static BOOL WINAPI t_ShowWindow(HWND h, int cmd)
{
    if (h == g_main) {
        BOOL r = r_ShowWindow(h, (cmd == SW_HIDE || cmd == SW_MINIMIZE) ? cmd : SW_SHOWNOACTIVATE);
        fit_window(h);
        return r;
    }
    return r_ShowWindow(h, cmd);
}

static int WINAPI t_GetSystemMetrics(int i)
{
    if (i == SM_CXSCREEN) return g_scr_w;
    if (i == SM_CYSCREEN) return g_scr_h;
    return r_GetSystemMetrics(i);
}

static void fit_window(HWND h)
{
    RECT r = { 0, 0, g_scr_w, g_scr_h };
    DWORD st = (DWORD)GetWindowLongA(h, GWL_STYLE);
    AdjustWindowRect(&r, st, FALSE);
    if (IsZoomed(h)) r_ShowWindow(h, SW_RESTORE);
    SetWindowPos(h, 0, 40, 40, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
}

static HWND WINAPI t_CreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR title, DWORD st, int x, int y, int w, int h, HWND parent, HMENU m, HINSTANCE inst, LPVOID p)
{
    HWND r;
    char t[128];
    if (!parent && (st & WS_POPUP)) {
        st = (st & ~WS_POPUP) | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        ex &= ~WS_EX_TOPMOST;
        wsprintfA(t, "SMACJP-TEST %lu", GetCurrentProcessId());
        title = t;
        r = r_CreateWindowExA(ex, cls, title, st, 40, 40, w, h, parent, m, inst, p);
        if (r) { g_main = r; fit_window(r); }
        LOG("main window %p %dx%d", r, w, h);
        return r;
    }
    return r_CreateWindowExA(ex, cls, title, st, x, y, w, h, parent, m, inst, p);
}

static BOOL WINAPI t_MoveWindow(HWND h, int x, int y, int w, int hh, BOOL rp)
{
    if (h == g_main) { fit_window(h); return TRUE; }
    return r_MoveWindow(h, x, y, w, hh, rp);
}

static BOOL WINAPI t_GetCursorPos(LPPOINT p)
{
    if (!g_main) return r_GetCursorPos(p);
    *p = g_fake;
    ClientToScreen(g_main, p);
    return TRUE;
}
static BOOL WINAPI t_SetCursorPos(int x, int y)
{
    POINT p = { x, y };
    if (g_main) { ScreenToClient(g_main, &p); g_fake = p; }
    return TRUE;
}
static SHORT WINAPI t_GetAsyncKeyState(int vk)
{
    if (vk == VK_LBUTTON) return g_fake_lb ? (SHORT)0x8000 : 0;
    if (vk == VK_RBUTTON) return g_fake_rb ? (SHORT)0x8000 : 0;
    if ((vk == VK_CONTROL || vk == VK_LCONTROL) && (g_fake_mod & 1)) return (SHORT)0x8000;
    if ((vk == VK_SHIFT || vk == VK_LSHIFT) && (g_fake_mod & 2)) return (SHORT)0x8000;
    if ((vk == VK_MENU || vk == VK_LMENU) && (g_fake_mod & 4)) return (SHORT)0x8000;
    return r_GetAsyncKeyState(vk);
}
static SHORT WINAPI t_GetKeyState(int vk)
{
    if (vk == VK_LBUTTON) return g_fake_lb ? (SHORT)0x8000 : 0;
    if (vk == VK_RBUTTON) return g_fake_rb ? (SHORT)0x8000 : 0;
    if ((vk == VK_CONTROL || vk == VK_LCONTROL) && (g_fake_mod & 1)) return (SHORT)0x8000;
    if ((vk == VK_SHIFT || vk == VK_LSHIFT) && (g_fake_mod & 2)) return (SHORT)0x8000;
    if ((vk == VK_MENU || vk == VK_LMENU) && (g_fake_mod & 4)) return (SHORT)0x8000;
    return r_GetKeyState(vk);
}

typedef HWND(WINAPI *GetFocus_t)(void);
static GetFocus_t r_GetFocus;
static HWND WINAPI t_GetFocus(void) { HWND h = r_GetFocus(); return (!h && g_main) ? g_main : h; }

static void post_mouse(UINT msg, WPARAM wp)
{
    PostMessageA(g_main, msg, wp, MAKELPARAM(g_fake.x, g_fake.y));
}

static void do_cmd(char *line)
{
    char c[32] = "";
    int a = 0, b = 0, n = 0;
    char s3[16] = "";
    sscanf(line, "%31s", c);
    if (!g_main) return;
    if (!strcmp(c, "mouse")) {
        sscanf(line, "%*s %d %d", &a, &b);
        g_fake.x = a; g_fake.y = b;
        post_mouse(WM_MOUSEMOVE, 0);
    } else if (!strcmp(c, "click") || !strcmp(c, "dclick")) {
        int right, times = !strcmp(c, "dclick") ? 2 : 1, i;
        sscanf(line, "%*s %d %d %15s", &a, &b, s3);
        right = s3[0] == 'r';
        g_fake.x = a; g_fake.y = b;
        post_mouse(WM_MOUSEMOVE, 0);
        Sleep(60);
        for (i = 0; i < times; i++) {
            if (right) g_fake_rb = 1; else g_fake_lb = 1;
            post_mouse(right ? (i ? WM_RBUTTONDBLCLK : WM_RBUTTONDOWN) : (i ? WM_LBUTTONDBLCLK : WM_LBUTTONDOWN), right ? MK_RBUTTON : MK_LBUTTON);
            Sleep(90);
            if (right) g_fake_rb = 0; else g_fake_lb = 0;
            post_mouse(right ? WM_RBUTTONUP : WM_LBUTTONUP, 0);
            Sleep(60);
        }
    } else if (!strcmp(c, "key")) {
        unsigned vk = 0;
        int mod = 0;
        n = 1;
        sscanf(line, "%*s %x %d %d", &vk, &n, &mod);
        g_fake_mod = mod;
        while (n-- > 0) {
            UINT sc = MapVirtualKeyA(vk, 0);
            UINT km = (mod & 4) ? WM_SYSKEYDOWN : WM_KEYDOWN;
            if (mod & 1) PostMessageA(g_main, WM_KEYDOWN, VK_CONTROL, 1);
            if (mod & 2) PostMessageA(g_main, WM_KEYDOWN, VK_SHIFT, 1);
            PostMessageA(g_main, km, vk, 1 | (sc << 16) | ((mod & 4) ? (1u << 29) : 0));
            if (vk >= 'A' && vk <= 'Z' && (mod & 1)) PostMessageA(g_main, WM_CHAR, vk - 'A' + 1, 1 | (sc << 16));
            else if ((vk >= 'A' && vk <= 'Z') && (mod & 4)) PostMessageA(g_main, WM_SYSCHAR, vk + 32, 1 | (sc << 16) | (1u << 29));
            else if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z') || vk == VK_RETURN || vk == VK_SPACE || vk == VK_ESCAPE || vk == VK_BACK)
                PostMessageA(g_main, WM_CHAR, (vk >= 'A' && vk <= 'Z') ? ((mod & 2) ? vk : vk + 32) : vk, 1 | (sc << 16));
            Sleep(60);
            PostMessageA(g_main, (mod & 4) ? WM_SYSKEYUP : WM_KEYUP, vk, 1 | (sc << 16) | (3u << 30));
            if (mod & 2) PostMessageA(g_main, WM_KEYUP, VK_SHIFT, 1 | (3u << 30));
            if (mod & 1) PostMessageA(g_main, WM_KEYUP, VK_CONTROL, 1 | (3u << 30));
            Sleep(150);
        }
        Sleep(200);
        g_fake_mod = 0;
    } else if (!strcmp(c, "char")) {
        char *p = line + 5;
        while (*p && *p != '\r' && *p != '\n') { PostMessageA(g_main, WM_CHAR, (u8)*p, 1); p++; Sleep(40); }
    }
}

static DWORD WINAPI ctl_thread(LPVOID q)
{
    char path[MAX_PATH], buf[4096];
    (void)q;
    wsprintfA(path, "%scmd.txt", g_devdir);
    for (;;) {
        FILE *f;
        Sleep(100);
        if (g_main) {
            RECT rc;
            GetClientRect(g_main, &rc);
            if (rc.right != g_scr_w || rc.bottom != g_scr_h) {
                LOG("窓の大きさ %dx%d → 戻す (style %08x)", rc.right, rc.bottom, GetWindowLongA(g_main, GWL_STYLE));
                SetWindowLongA(g_main, GWL_STYLE, (GetWindowLongA(g_main, GWL_STYLE) & ~(WS_MAXIMIZE | WS_POPUP)) | WS_CAPTION | WS_SYSMENU);
                fit_window(g_main);
            }
        }
        f = fopen(path, "rb");
        if (!f) continue;
        {
            size_t n = fread(buf, 1, sizeof buf - 1, f);
            char *ln, *ctx = 0;
            fclose(f);
            buf[n] = 0;
            DeleteFileA(path);
            for (ln = strtok_s(buf, "\n", &ctx); ln; ln = strtok_s(0, "\n", &ctx)) {
                LOG("cmd %s", ln);
                if (!strncmp(ln, "wait", 4)) Sleep(atoi(ln + 5));
                else do_cmd(ln);
            }
        }
    }
}

static void ctl_install(void)
{
    HMODULE exe = GetModuleHandleA(0);
    r_GetSystemMetrics = (GetSystemMetrics_t)patch_iat(exe, "USER32.dll", "GetSystemMetrics", t_GetSystemMetrics);
    r_CreateWindowExA = (CreateWindowExA_t)patch_iat(exe, "USER32.dll", "CreateWindowExA", t_CreateWindowExA);
    r_GetCursorPos = (GetCursorPos_t)patch_iat(exe, "USER32.dll", "GetCursorPos", t_GetCursorPos);
    r_SetCursorPos = (SetCursorPos_t)patch_iat(exe, "USER32.dll", "SetCursorPos", t_SetCursorPos);
    r_GetAsyncKeyState = (GetAsyncKeyState_t)patch_iat(exe, "USER32.dll", "GetAsyncKeyState", t_GetAsyncKeyState);
    r_GetKeyState = (GetAsyncKeyState_t)patch_iat(exe, "USER32.dll", "GetKeyState", t_GetKeyState);
    r_MoveWindow = (MoveWindow_t)patch_iat(exe, "USER32.dll", "MoveWindow", t_MoveWindow);
    if (!r_GetSystemMetrics) r_GetSystemMetrics = GetSystemMetrics;
    if (!r_CreateWindowExA) r_CreateWindowExA = CreateWindowExA;
    if (!r_GetCursorPos) r_GetCursorPos = GetCursorPos;
    if (!r_SetCursorPos) r_SetCursorPos = SetCursorPos;
    if (!r_GetAsyncKeyState) r_GetAsyncKeyState = GetAsyncKeyState;
    if (!r_GetKeyState) r_GetKeyState = GetKeyState;
    if (!r_MoveWindow) r_MoveWindow = MoveWindow;
    r_ShowWindow = (ShowWindow_t)patch_iat(exe, "USER32.dll", "ShowWindow", t_ShowWindow);
    r_GetFocus = (GetFocus_t)patch_iat(exe, "USER32.dll", "GetFocus", t_GetFocus);
    if (!r_ShowWindow) r_ShowWindow = ShowWindow;
}

static LONG WINAPI crash_log(EXCEPTION_POINTERS *e)
{
    CONTEXT *c = e->ContextRecord;
    DWORD *sp = (DWORD *)c->Esp;
    int i;
    static int cnt;
    if (e->ExceptionRecord->ExceptionCode != 0xC0000005 && e->ExceptionRecord->ExceptionCode != 0xC0000094) return EXCEPTION_CONTINUE_SEARCH;
    if (e->ExceptionRecord->ExceptionCode == 0xC0000005 && e->ExceptionRecord->ExceptionInformation[0] == 1
        && (e->ExceptionRecord->ExceptionInformation[1] & 0xFF0) == 0 && (DWORD)e->ExceptionRecord->ExceptionAddress == 0) return EXCEPTION_CONTINUE_SEARCH;
    if ((DWORD)e->ExceptionRecord->ExceptionAddress >= 0x5A7E00 && (DWORD)e->ExceptionRecord->ExceptionAddress < 0x5A7F00) return EXCEPTION_CONTINUE_SEARCH;
    if (++cnt > 8) return EXCEPTION_CONTINUE_SEARCH;
    LOG("例外 %08lx at %08lx eax=%08lx ebx=%08lx ecx=%08lx edx=%08lx esi=%08lx edi=%08lx esp=%08lx ebp=%08lx",
        e->ExceptionRecord->ExceptionCode, (DWORD)e->ExceptionRecord->ExceptionAddress,
        c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi, c->Esp, c->Ebp);
    if (e->ExceptionRecord->ExceptionCode == 0xC0000005)
        LOG("  access %s %08lx", e->ExceptionRecord->ExceptionInformation[0] ? "write" : "read", (DWORD)e->ExceptionRecord->ExceptionInformation[1]);
    if (!IsBadReadPtr(sp, 64 * 4))
        for (i = 0; i < 64; i++) if (sp[i] >= 0x401000 && sp[i] < 0x700000) LOG("  stack[%d] %08lx", i, sp[i]);
    return EXCEPTION_CONTINUE_SEARCH;
}

static void ctl_start(void)
{
    if (!g_dev) return;
    AddVectoredExceptionHandler(1, crash_log);
    ctl_install();
    CreateThread(0, 0, ctl_thread, 0, 0, 0);
}
