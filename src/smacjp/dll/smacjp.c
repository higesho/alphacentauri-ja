#define _CRT_SECURE_NO_WARNINGS
/*
 * SMAC / SMAX 日本語化 DLL（winmm.dll の代理）
 *
 * - 文字列は EUC-JP（2 バイトとも 0xA1〜0xFE）で持つ。ゲームの構文記号（$ ^ { } # ; など）と重ならない。
 * - GDI の TextOutA / GetTextExtentPoint32A / CreateFontIndirectA を取り込み表で横取りし、
 *   日本語の部分だけ日本語フォントで描く（英数字は元のフォントのまま）。
 * - 大文字化（CharUpperA / CharLowerA）は ASCII だけ変える。
 * - 行の折り返し（Font::find_line_break_l）を日本語の字の間でも折れるものに差し替える。
 * - txt の読み込み（CreateFileA）を訳した txt に振り替える。
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <intrin.h>

typedef unsigned char u8;
typedef unsigned int u32;

static HMODULE g_self;
static char g_gamedir[MAX_PATH];
static char g_devdir[MAX_PATH];   /* <ゲーム>\SMACJP（あれば開発用） */
static char g_cachedir[MAX_PATH]; /* 組み立てた txt の置き場 */
static int g_dev;
static FILE *g_log;
static CRITICAL_SECTION g_cs;

static void LOG(const char *fmt, ...)
{
    va_list ap;
    if (!g_log) return;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

#include "smacjp_data.h"

/* ===================== EUC-JP → UTF-16 ===================== */
static WCHAR g_euc[94 * 94];

static void init_euc(void)
{
    int a, b;
    for (a = 0; a < 94; a++)
        for (b = 0; b < 94; b++) {
            /* EUC → Shift_JIS に直して cp932 で変換（cp932 はどの Windows にもある） */
            int j1 = a + 0x21, j2 = b + 0x21, s1, s2;
            char sj[2];
            WCHAR w = 0;
            s1 = ((j1 + 1) >> 1) + (j1 <= 0x5E ? 0x70 : 0xB0);
            if (j1 & 1) s2 = j2 + (j2 <= 0x5F ? 0x1F : 0x20);
            else s2 = j2 + 0x7E;
            sj[0] = (char)s1; sj[1] = (char)s2;
            if (MultiByteToWideChar(932, MB_ERR_INVALID_CHARS, sj, 2, &w, 1) != 1) w = 0x3013; /* 〓 */
            g_euc[a * 94 + b] = w;
        }
}

static int is_lead(u8 c) { return c >= 0xA1 && c <= 0xFE; }

/* cp1252 の 0x80〜0x9F */
static const WCHAR cp1252_hi[32] = {
    0x20AC,0x0081,0x201A,0x0192,0x201E,0x2026,0x2020,0x2021,0x02C6,0x2030,0x0160,0x2039,0x0152,0x008D,0x017D,0x008F,
    0x0090,0x2018,0x2019,0x201C,0x201D,0x2022,0x2013,0x2014,0x02DC,0x2122,0x0161,0x203A,0x0153,0x009D,0x017E,0x0178 };

/* 1 字ぶん読む。戻り値は消費バイト数。jp は日本語フォントで描くか */
static int dec1(const u8 *s, int n, WCHAR *w, int *jp)
{
    u8 c = s[0];
    if (c < 0x80) { *w = c; *jp = 0; return 1; }
    if (is_lead(c) && n >= 2 && is_lead(s[1])) {
        *w = g_euc[(c - 0xA1) * 94 + (s[1] - 0xA1)];
        *jp = 1;
        return 2;
    }
    *w = c < 0xA0 ? cp1252_hi[c - 0x80] : c;
    *jp = 0;
    return 1;
}

static int has_jp(const u8 *s, int n)
{
    int i;
    for (i = 0; i + 1 < n; i++)
        if (is_lead(s[i]) && is_lead(s[i + 1])) return 1;
    return 0;
}

/* ===================== フォント ===================== */
typedef struct { HFONT orig, jp; int asc_o, desc_o, asc_j, desc_j; } FontPair;
#define MAXFP 256
static FontPair g_fp[MAXFP];
static int g_nfp;
static HDC g_mdc; /* 計測用 */
static WCHAR g_jpface[LF_FACESIZE] = L"MS Gothic";
static int g_minpx = 10;

typedef HFONT(WINAPI *CreateFontIndirectA_t)(const LOGFONTA *);
typedef BOOL(WINAPI *TextOutA_t)(HDC, int, int, LPCSTR, int);
typedef BOOL(WINAPI *GetTextExtentPoint32A_t)(HDC, LPCSTR, int, LPSIZE);
typedef LPSTR(WINAPI *CharUpperA_t)(LPSTR);
typedef HANDLE(WINAPI *CreateFileA_t)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
static CreateFontIndirectA_t r_CreateFontIndirectA;
static TextOutA_t r_TextOutA;
static GetTextExtentPoint32A_t r_GetTextExtentPoint32A;
static CharUpperA_t r_CharUpperA, r_CharLowerA;
static CreateFileA_t r_CreateFileA;

static void metrics(HFONT f, int *asc, int *desc)
{
    TEXTMETRICW tm;
    HGDIOBJ old = SelectObject(g_mdc, f);
    GetTextMetricsW(g_mdc, &tm);
    SelectObject(g_mdc, old);
    *asc = tm.tmAscent;
    *desc = tm.tmDescent;
}

/*
 * ゲームは画面を開くたびにフォントを作り直して消す。消されたフォントの組は外し、
 * 表が満ちたら消えたフォントの組から使い直す（以前は 256 個を超えると先頭の 1 組だけを
 * 使い回し、使用中のフォントが組を失って日本語が Shift-JIS として化けていた）
 */
static FontPair *make_pair(HFONT f, const LOGFONTA *lf)
{
    LOGFONTW w;
    int i, px;
    FontPair *p = 0;
    memset(&w, 0, sizeof w);
    px = lf->lfHeight < 0 ? -lf->lfHeight : lf->lfHeight;
    if (px == 0) px = 12;
    if (px < g_minpx) px = g_minpx;
    w.lfHeight = -px;
    w.lfWeight = lf->lfWeight;
    w.lfItalic = 0;
    w.lfUnderline = lf->lfUnderline;
    w.lfCharSet = SHIFTJIS_CHARSET;
    w.lfOutPrecision = OUT_DEFAULT_PRECIS;
    w.lfQuality = NONANTIALIASED_QUALITY;
    w.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;
    lstrcpyW(w.lfFaceName, g_jpface);
    EnterCriticalSection(&g_cs);
    for (i = 0; i < g_nfp; i++)
        if (g_fp[i].orig == f) { p = &g_fp[i]; if (p->jp) DeleteObject(p->jp); break; }
    if (!p && g_nfp >= MAXFP) { /* 満ちたら、もう無いフォントの組を片付ける */
        int k = 0;
        for (i = 0; i < g_nfp; i++) {
            if (GetObjectType(g_fp[i].orig) == OBJ_FONT) g_fp[k++] = g_fp[i];
            else if (g_fp[i].jp) DeleteObject(g_fp[i].jp);
        }
        g_nfp = k;
    }
    if (!p) {
        if (g_nfp < MAXFP) p = &g_fp[g_nfp++];
        else { p = &g_fp[0]; if (p->jp) DeleteObject(p->jp); }
    }
    p->orig = f;
    p->jp = CreateFontIndirectW(&w);
    metrics(f, &p->asc_o, &p->desc_o);
    metrics(p->jp, &p->asc_j, &p->desc_j);
    LeaveCriticalSection(&g_cs);
    LOG("font %s h=%d w=%d -> jp %dpx (asc %d/%d) n=%d", lf->lfFaceName, lf->lfHeight, lf->lfWeight, px, p->asc_o, p->asc_j, g_nfp);
    return p;
}

static HFONT WINAPI my_CreateFontIndirectA(const LOGFONTA *lf)
{
    HFONT f = r_CreateFontIndirectA(lf);
    if (f) make_pair(f, lf);
    return f;
}

typedef BOOL(WINAPI *DeleteObject_t)(HGDIOBJ);
static DeleteObject_t r_DeleteObject;
static BOOL WINAPI my_DeleteObject(HGDIOBJ h)
{
    BOOL r = r_DeleteObject(h);
    if (r && h && GetObjectType(h) == 0) {
        int i;
        EnterCriticalSection(&g_cs);
        for (i = 0; i < g_nfp; i++)
            if (g_fp[i].orig == (HFONT)h) {
                if (g_fp[i].jp) DeleteObject(g_fp[i].jp);
                g_fp[i] = g_fp[--g_nfp];
                break;
            }
        LeaveCriticalSection(&g_cs);
    }
    return r;
}

static FontPair *find_pair(HFONT f)
{
    int i;
    LOGFONTA lf;
    for (i = 0; i < g_nfp; i++)
        if (g_fp[i].orig == f) return &g_fp[i];
    /* 組の無いフォント（ゲームが作ったものでない等）は、その場で組を作る */
    if (f && GetObjectType(f) == OBJ_FONT && GetObjectA(f, sizeof lf, &lf)) return make_pair(f, &lf);
    return 0;
}

/* 文字列を「元フォントの区間」と「日本語フォントの区間」に分けて UTF-16 にする */
#define MAXW 2048
typedef struct { int start, len, jp; } Run;

static int split_runs(const u8 *s, int n, WCHAR *w, int *nw, Run *runs, int maxruns, int *map)
{
    int i = 0, k = 0, nr = 0;
    while (i < n && k < MAXW - 1) {
        int jp, c;
        WCHAR ch;
        /* 日本語と日本語の間の半角空白 1 つは描かない（行をつないだときに入る空白） */
        if (s[i] == ' ' && k > 0 && w[k - 1] >= 0x3000 && i + 2 < n && is_lead(s[i + 1]) && is_lead(s[i + 2])) {
            if (map) map[i] = k;
            i++;
            continue;
        }
        c = dec1(s + i, n - i, &ch, &jp);
        if (map) { map[i] = k; if (c == 2) map[i + 1] = k; }
        if (nr == 0 || runs[nr - 1].jp != jp) {
            if (nr >= maxruns) break;
            runs[nr].start = k; runs[nr].len = 0; runs[nr].jp = jp; nr++;
        }
        w[k++] = ch;
        runs[nr - 1].len++;
        i += c;
    }
    if (map) map[i < n ? i : n] = k;
    *nw = k;
    return nr;
}

static int run_width(HDC dc, HFONT f, const WCHAR *w, int n, int *h)
{
    SIZE sz = { 0, 0 };
    HGDIOBJ old = SelectObject(dc, f);
    GetTextExtentPoint32W(dc, w, n, &sz);
    SelectObject(dc, old);
    if (h && sz.cy > *h) *h = sz.cy;
    return sz.cx;
}

static void init_u2e(void);
static unsigned short *g_u2e;

/*
 * 打ち出し演出（1 字ずつ出す欄）は、先頭からの部分文字列と新しく出た 1 バイトを交互に描く。
 * 日本語の字の片割れ 1 バイトだけのときは描かず（幅 0）、末尾が前半だけで切れていれば削る
 */
static int euc_trim(const u8 *s, int n)
{
    int i = 0;
    if (n == 1 && s[0] >= 0xA1) return 0;
    while (i < n) {
        if (s[i] >= 0xA1 && i + 1 < n && s[i + 1] >= 0xA1) i += 2;
        else if (s[i] >= 0xA1 && i + 1 == n && i > 0) return n - 1;
        else i++;
    }
    return n;
}

static BOOL WINAPI my_GetTextExtentPoint32A(HDC dc, LPCSTR s, int n, LPSIZE sz)
{
    WCHAR w[MAXW];
    Run runs[256];
    int nw, nr, i, cx = 0, cy = 0;
    HFONT cur;
    FontPair *p;
    if (s && n == 1 && (u8)s[0] >= 0xA1 && (u8)s[1] >= 0xA1) n = 2; /* ラベルの頭 1 字だけを描く所 */
    if (s && n > 0) n = euc_trim((const u8 *)s, n);
    if (s && n == 0) { BOOL r = r_GetTextExtentPoint32A(dc, " ", 1, sz); sz->cx = 0; return r; }
    if (!s || n <= 0 || !has_jp((const u8 *)s, n)) return r_GetTextExtentPoint32A(dc, s, n, sz);
    cur = (HFONT)GetCurrentObject(dc, OBJ_FONT);
    p = find_pair(cur);
    if (!p) return r_GetTextExtentPoint32A(dc, s, n, sz);
    nr = split_runs((const u8 *)s, n, w, &nw, runs, 256, 0);
    for (i = 0; i < nr; i++)
        cx += run_width(dc, runs[i].jp ? p->jp : cur, w + runs[i].start, runs[i].len, &cy);
    sz->cx = cx;
    sz->cy = cy;
    /* 1 字だけの文字列（ボタンの頭文字）は狭い枠に入るよう幅を詰めて申告する（描くのは枠の中央） */
    if (n == 2 && s[2] == 0 && cx > 12) sz->cx = 12;
    return TRUE;
}

static BOOL WINAPI my_TextOutA(HDC dc, int x, int y, LPCSTR s, int n)
{
    WCHAR w[MAXW];
    Run runs[256];
    int nw, nr, i, total = 0;
    UINT align;
    HFONT cur;
    FontPair *p;
    if (s && n == 1 && (u8)s[0] >= 0xA1 && (u8)s[1] >= 0xA1) n = 2; /* ラベルの頭 1 字だけを描く所 */
#ifdef SMACJP_TEST
    if (g_dev && s && n > 1) { /* 試験: 片割れのある文字列を記録 */
        int i2 = 0, bad = 0;
        while (i2 < n) { if ((u8)s[i2] >= 0xA1) { if (i2 + 1 < n && (u8)s[i2 + 1] >= 0xA1) i2 += 2; else { if (i2 + 1 < n) bad = 1; i2++; } } else i2++; }
        if (!bad && !has_jp((const u8 *)s, n)) { /* 試験: 英字 3 文字以上が続く描画を 1 度だけ記録（未訳さがし） */
            static u32 seen[8192]; int k, run = 0, hit = 0; u32 h = 2166136261u;
            for (k = 0; k < n; k++) { u8 c = (u8)s[k]; h = (h ^ c) * 16777619u; if ((c | 32) >= 'a' && (c | 32) <= 'z') { if (++run >= 3) hit = 1; } else run = 0; }
            if (hit && h) { u32 *q = &seen[h & 8191]; int t; for (t = 0; t < 8 && *q && *q != h; t++) q = &seen[(h + t + 1) & 8191]; if (*q != h) { *q = h; LOG("英 [%.*s] @%x", n < 200 ? n : 200, s, (u32)_ReturnAddress()); } }
        }
        if (bad) { char hx[200]; int k2, m2 = n < 60 ? n : 60; hx[0] = 0; for (k2 = 0; k2 < m2; k2++) wsprintfA(hx + lstrlenA(hx), "%02x", (u8)s[k2]); { u32 *sp=(u32*)_AddressOfReturnAddress(); char b[200]; int k, m=0; b[0]=0; for(k=0;k<120&&m<10;k++) if(sp[k]>0x401000&&sp[k]<0x670000){ wsprintfA(b+lstrlenA(b)," %x",sp[k]); m++; } LOG("片割れ %s st=%s", hx, b); } }
    }
#endif
    if (s && n > 0) {
        n = euc_trim((const u8 *)s, n);
        if (n == 0) return TRUE;
    }
    if (!s || n <= 0 || !has_jp((const u8 *)s, n)) return r_TextOutA(dc, x, y, s, n);
    cur = (HFONT)GetCurrentObject(dc, OBJ_FONT);
    p = find_pair(cur);
#ifdef SMACJP_TEST
    if (!p) { char hx[200]; int k2, m2 = n < 60 ? n : 60; hx[0] = 0; for (k2 = 0; k2 < m2; k2++) wsprintfA(hx + lstrlenA(hx), "%02x", (u8)s[k2]); LOG("NOPAIR font=%p %s @%x", cur, hx, (u32)_ReturnAddress()); }
#endif
    if (!p) return r_TextOutA(dc, x, y, s, n);
    nr = split_runs((const u8 *)s, n, w, &nw, runs, 256, 0);
    align = GetTextAlign(dc);
    if (align & TA_UPDATECP) return r_TextOutA(dc, x, y, s, n);
    if ((align & (TA_CENTER | TA_RIGHT | TA_LEFT)) != TA_LEFT) {
        for (i = 0; i < nr; i++) total += run_width(dc, runs[i].jp ? p->jp : cur, w + runs[i].start, runs[i].len, 0);
        if ((align & TA_CENTER) == TA_CENTER) x -= total / 2;
        else if (align & TA_RIGHT) x -= total;
        SetTextAlign(dc, (align & ~(TA_CENTER | TA_RIGHT)) | TA_LEFT);
    }
    for (i = 0; i < nr; i++) {
        int yy = y, wd;
        if (runs[i].jp) {
            if ((align & TA_BASELINE) == TA_BASELINE) yy = y;
            else if (align & TA_BOTTOM) yy = y - (p->desc_o - p->desc_j);
            else yy = y + (p->asc_o - p->asc_j) - (p->asc_o > p->asc_j ? 1 : 0); /* 行の上下の線に掛からないよう 1 ドット上げる */
            SelectObject(dc, p->jp);
        }
        TextOutW(dc, x, yy, w + runs[i].start, runs[i].len);
        if (runs[i].jp) SelectObject(dc, cur);
        wd = run_width(dc, runs[i].jp ? p->jp : cur, w + runs[i].start, runs[i].len, 0);
        x += wd;
    }
    SetTextAlign(dc, align);
    return TRUE;
}

/* ===================== 大文字・小文字 ===================== */
static LPSTR WINAPI my_CharUpperA(LPSTR s)
{
    u8 *p;
    if (!((u32)s >> 16)) {
        u32 c = (u32)s & 0xFF;
        if (c >= 'a' && c <= 'z') c -= 32;
        return (LPSTR)(size_t)c;
    }
    for (p = (u8 *)s; *p; p++) {
        if (is_lead(p[0]) && is_lead(p[1])) { p++; continue; }
        if (*p >= 'a' && *p <= 'z') *p -= 32;
    }
    return s;
}
static LPSTR WINAPI my_CharLowerA(LPSTR s)
{
    u8 *p;
    if (!((u32)s >> 16)) {
        u32 c = (u32)s & 0xFF;
        if (c >= 'A' && c <= 'Z') c += 32;
        return (LPSTR)(size_t)c;
    }
    for (p = (u8 *)s; *p; p++) {
        if (is_lead(p[0]) && is_lead(p[1])) { p++; continue; }
        if (*p >= 'A' && *p <= 'Z') *p += 32;
    }
    return s;
}

/* ===================== 折り返し ===================== */
typedef struct {
    int field_0, flags;
    HFONT font;
    int line_height, height, internal_leading, ascent, descent, field_20;
    char *fot;
} GameFont;
static int *g_line_used; /* BufferStrHeight */

/* 行頭に来てはいけない字 */
static int no_start(WCHAR c)
{
    static const WCHAR t[] = L"、。，．・：；？！ー」』）】〕〉》｝］ぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮヵヶ…‥々〜～゛゜,.!?:;)]}%";
    return c && wcschr(t, c) != 0;
}
/* 行末に来てはいけない字 */
static int no_end(WCHAR c)
{
    static const WCHAR t[] = L"「『（【〔〈《｛［(";
    return c && wcschr(t, c) != 0;
}

/*
 * 元の Font::find_line_break_l と同じ約束で動く:
 *   *brk  … この行に残っている幅（入力）。全部入れば残りを返す
 *   戻り値 … 次の行の始まり（入りきらないとき）、NULL（全部入ったとき）
 *   g_line_used … この行で使った幅（全部入ったときに足す）
 */
static char *__fastcall my_find_line_break(GameFont *f, void *edx_unused, char *input, int *brk, int len)
{
    static WCHAR w[MAXW];
    static int map[MAXW * 2 + 2];
    static int pos[MAXW + 1];
    static Run runs[512];
    int nw, nr, i, k, avail = *brk, n;
    HGDIOBJ old;
    (void)edx_unused;
    if (len <= 0) return NULL;
    n = (int)strlen(input);
    if (n > len) n = len;
    if (n > MAXW) n = MAXW;
    EnterCriticalSection(&g_cs);
    nr = split_runs((const u8 *)input, n, w, &nw, runs, 512, map);
    /* 字ごとの右端の位置 */
    {
        FontPair *p = find_pair(f->font);
        int x = 0;
        pos[0] = 0;
        for (i = 0; i < nr; i++) {
            HFONT hf = (runs[i].jp && p) ? p->jp : f->font;
            int fit, j;
            SIZE sz;
            static int dx[MAXW];
            old = SelectObject(g_mdc, hf);
            GetTextExtentExPointW(g_mdc, w + runs[i].start, runs[i].len, 0x7fffffff, &fit, dx, &sz);
            SelectObject(g_mdc, old);
            for (j = 0; j < runs[i].len; j++) pos[runs[i].start + j + 1] = x + dx[j];
            x += sz.cx;
        }
    }
    /* 全部入る */
    if (pos[nw] <= avail) {
        *g_line_used += avail - (avail - pos[nw]);
        *brk = avail - pos[nw];
        LeaveCriticalSection(&g_cs);
        return NULL;
    }
    /* 入る最後の折れ目を探す。折れ目 k は「k 字目の前」 */
    {
        int best = -1, firstbrk = -1;
        for (k = 1; k < nw; k++) {
            WCHAR a = w[k - 1], b = w[k];
            int ok;
            if (b == ' ') ok = 1;                 /* 空白の前（空白は飛ばす） */
            else if (a == ' ') ok = 0;            /* 空白の後ろは上で扱う */
            else if (a >= 0x3000 || b >= 0x3000) ok = !no_start(b) && !no_end(a);
            else ok = 0;                          /* 英単語の中 */
            if (!ok) continue;
            if (firstbrk < 0) firstbrk = k;
            if (pos[k] <= avail) best = k;
            else break;
        }
        if (best > 0) {
            int bi;
            /* 字の番号 → バイト位置 */
            for (bi = 0; bi < n && map[bi] < best; bi++) ;
            *brk = 0;
            LeaveCriticalSection(&g_cs);
            if (input[bi] == ' ') bi++;
            return input + bi;
        }
        /* 最初の折れ目までも入らない */
        *brk = 0;
        LeaveCriticalSection(&g_cs);
        if (*g_line_used) return input; /* 次の行へ送る */
        if (firstbrk > 0) {
            int bi;
            for (bi = 0; bi < n && map[bi] < firstbrk; bi++) ;
            if (input[bi] == ' ') bi++;
            return input + bi;
        }
        return NULL;
    }
}

/* ===================== txt の振り替え ===================== */
static const char *base_name(const char *p)
{
    const char *b = p, *q;
    for (q = p; *q; q++)
        if (*q == '\\' || *q == '/' || *q == ':') b = q + 1;
    return b;
}

/* 振り替え先を返す（なければ 0）。ゲームのフォルダとその下のフォルダ（scenarios など）の中のファイル */
static int redirect_path(const char *name, char *out)
{
    const char *b = base_name(name), *rel;
    char full[MAX_PATH * 2];
    int gl = lstrlenA(g_gamedir);
    DWORD at;
    if (!b[0]) return 0;
    if (b == name) {
        rel = b; /* フォルダなし */
    } else {
        char head[MAX_PATH * 2];
        DWORD n = GetFullPathNameA(name, sizeof full, full, 0);
        if (!n || n >= sizeof full || lstrlenA(full) <= gl) return 0;
        lstrcpynA(head, full, gl + 1);
        if (lstrcmpiA(head, g_gamedir)) return 0;
        rel = full + gl;
    }
    if (lstrlenA(rel) > MAX_PATH) return 0;
    if (g_dev) {
        wsprintfA(out, "%stxt\\%s", g_devdir, rel);
        at = GetFileAttributesA(out);
        if (at != INVALID_FILE_ATTRIBUTES && !(at & FILE_ATTRIBUTE_DIRECTORY)) return 1;
    }
    if (g_cachedir[0]) {
        wsprintfA(out, "%s%s", g_cachedir, rel);
        at = GetFileAttributesA(out);
        if (at != INVALID_FILE_ATTRIBUTES && !(at & FILE_ATTRIBUTE_DIRECTORY)) return 1;
    }
    return 0;
}

/*
 * ファイル名の受け渡し。ゲームの中の文字は EUC-JP なので、セーブ名などの日本語は
 * パスの部品ごとに「EUC-JP として正しい部品」だけ Unicode に直して W 版の関数を使う。
 * それ以外の部品（ふつうのフォルダ名など）は今までどおりシステムの文字コードで読む。
 */
/* g_u2e: UTF-16 → EUC（上位・下位バイト）。0 は無し（宣言は上の方） */
static void init_u2e(void)
{
    int i;
    if (g_u2e) return;
    g_u2e = (unsigned short *)calloc(65536, sizeof(unsigned short));
    if (!g_u2e) return;
    for (i = 94 * 94 - 1; i >= 0; i--) {
        WCHAR w = g_euc[i];
        if (w && (w != 0x3013 || i == (0xA2 - 0xA1) * 94 + (0xAE - 0xA1)))
            g_u2e[w] = (unsigned short)(((i / 94 + 0xA1) << 8) | (i % 94 + 0xA1));
    }
}
static int comp_is_euc(const u8 *p, int n)
{
    int i = 0, hi = 0;
    while (i < n) {
        if (p[i] < 0x80) { i++; continue; }
        if (i + 1 < n && p[i] >= 0xA1 && p[i] <= 0xFE && p[i + 1] >= 0xA1 && p[i + 1] <= 0xFE) { i += 2; hi = 1; continue; }
        return 0;
    }
    return hi;
}
/* 日本語（EUC）の部品があれば w に直して 1 を返す。なければ 0（A 版をそのまま使う） */
static int path_a2w(const char *a, WCHAR *w, int max)
{
    const u8 *p = (const u8 *)a;
    int o = 0, any = 0;
    if (!a) return 0;
    {
        const u8 *q;
        for (q = p; *q; q++) if (*q >= 0x80) break;
        if (!*q) return 0;
    }
    while (*p) {
        const u8 *e = p;
        int n;
        while (*e && *e != '\\' && *e != '/') e++;
        n = (int)(e - p);
        if (n > 0 && comp_is_euc(p, n)) {
            int i = 0;
            any = 1;
            while (i < n && o < max - 1) {
                if (p[i] < 0x80) { w[o++] = p[i]; i++; }
                else { w[o++] = g_euc[(p[i] - 0xA1) * 94 + (p[i + 1] - 0xA1)]; i += 2; }
            }
        } else if (n > 0) {
            int k = MultiByteToWideChar(CP_ACP, 0, (const char *)p, n, w + o, max - 1 - o);
            if (k <= 0) return 0;
            o += k;
        }
        if (*e && o < max - 1) { w[o++] = *e; e++; }
        p = e;
        if (o >= max - 1) return 0;
    }
    w[o] = 0;
    return any;
}
/* 一覧で返す名前: 日本語が全部 EUC にできるなら EUC、そうでなければシステムの文字コード */
static void name_w2a(const WCHAR *w, char *a, int max)
{
    int i, o = 0, hi = 0, ok = 1;
    init_u2e();
    for (i = 0; w[i]; i++) {
        if (w[i] < 0x80) continue;
        hi = 1;
        if (!g_u2e || !g_u2e[w[i]]) { ok = 0; break; }
    }
    if (hi && ok) {
        for (i = 0; w[i] && o < max - 2; i++) {
            if (w[i] < 0x80) a[o++] = (char)w[i];
            else { a[o++] = (char)(g_u2e[w[i]] >> 8); a[o++] = (char)(g_u2e[w[i]] & 0xFF); }
        }
        a[o] = 0;
        return;
    }
    if (!WideCharToMultiByte(CP_ACP, 0, w, -1, a, max, 0, 0)) a[0] = 0;
}

static void *patch_iat(HMODULE m, const char *dll, const char *fn, void *nf);

static HANDLE WINAPI my_CreateFileA(LPCSTR name, DWORD acc, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD fl, HANDLE tmpl)
{
    char alt[MAX_PATH * 2];
    if (name && !(acc & GENERIC_WRITE) && disp == OPEN_EXISTING) {
        const char *b = base_name(name);
        int l = lstrlenA(b);
        /* 訳した txt と、名前を日本語にしたシナリオ（.sc）・マップ（.mp） */
        if (((l > 4 && !lstrcmpiA(b + l - 4, ".txt")) || (l > 3 && (!lstrcmpiA(b + l - 3, ".sc") || !lstrcmpiA(b + l - 3, ".mp")))) && redirect_path(name, alt)) {
            LOG("open %s -> %s", name, alt);
            return r_CreateFileA(alt, acc, share, sa, disp, fl, tmpl);
        }
        if (g_dev) LOG("open %s", name);
    }
    {
        WCHAR w[MAX_PATH * 2];
        if (path_a2w(name, w, MAX_PATH * 2)) return CreateFileW(w, acc, share, sa, disp, fl, tmpl);
    }
    return r_CreateFileA(name, acc, share, sa, disp, fl, tmpl);
}

/* ---- 日本語のファイル名を使う関数（セーブの既定の名前に勢力名が入る） ---- */
typedef BOOL(WINAPI *DeleteFileA_t)(LPCSTR);
typedef BOOL(WINAPI *MoveFileA_t)(LPCSTR, LPCSTR);
typedef BOOL(WINAPI *CreateDirectoryA_t)(LPCSTR, LPSECURITY_ATTRIBUTES);
typedef BOOL(WINAPI *SetCurrentDirectoryA_t)(LPCSTR);
typedef HANDLE(WINAPI *FindFirstFileA_t)(LPCSTR, LPWIN32_FIND_DATAA);
typedef BOOL(WINAPI *FindNextFileA_t)(HANDLE, LPWIN32_FIND_DATAA);
static DeleteFileA_t r_DeleteFileA;
static MoveFileA_t r_MoveFileA;
static CreateDirectoryA_t r_CreateDirectoryA;
static SetCurrentDirectoryA_t r_SetCurrentDirectoryA;
static FindFirstFileA_t r_FindFirstFileA;
static FindNextFileA_t r_FindNextFileA;

static BOOL WINAPI my_DeleteFileA(LPCSTR a)
{
    WCHAR w[MAX_PATH * 2];
    if (path_a2w(a, w, MAX_PATH * 2)) return DeleteFileW(w);
    return r_DeleteFileA(a);
}
static BOOL WINAPI my_MoveFileA(LPCSTR a, LPCSTR b)
{
    WCHAR wa[MAX_PATH * 2], wb[MAX_PATH * 2];
    int ca = path_a2w(a, wa, MAX_PATH * 2), cb = path_a2w(b, wb, MAX_PATH * 2);
    if (!ca && !cb) return r_MoveFileA(a, b);
    if (!ca && !MultiByteToWideChar(CP_ACP, 0, a, -1, wa, MAX_PATH * 2)) return FALSE;
    if (!cb && !MultiByteToWideChar(CP_ACP, 0, b, -1, wb, MAX_PATH * 2)) return FALSE;
    return MoveFileW(wa, wb);
}
static BOOL WINAPI my_CreateDirectoryA(LPCSTR a, LPSECURITY_ATTRIBUTES sa)
{
    WCHAR w[MAX_PATH * 2];
    if (path_a2w(a, w, MAX_PATH * 2)) return CreateDirectoryW(w, sa);
    return r_CreateDirectoryA(a, sa);
}
static BOOL WINAPI my_SetCurrentDirectoryA(LPCSTR a)
{
    WCHAR w[MAX_PATH * 2];
    if (path_a2w(a, w, MAX_PATH * 2)) return SetCurrentDirectoryW(w);
    return r_SetCurrentDirectoryA(a);
}
static void fd_w2a(const WIN32_FIND_DATAW *w, LPWIN32_FIND_DATAA a)
{
    a->dwFileAttributes = w->dwFileAttributes;
    a->ftCreationTime = w->ftCreationTime;
    a->ftLastAccessTime = w->ftLastAccessTime;
    a->ftLastWriteTime = w->ftLastWriteTime;
    a->nFileSizeHigh = w->nFileSizeHigh;
    a->nFileSizeLow = w->nFileSizeLow;
    a->dwReserved0 = w->dwReserved0;
    a->dwReserved1 = w->dwReserved1;
    name_w2a(w->cFileName, a->cFileName, MAX_PATH);
    if (!WideCharToMultiByte(CP_ACP, 0, w->cAlternateFileName, -1, a->cAlternateFileName, 14, 0, 0)) a->cAlternateFileName[0] = 0;
}
static HANDLE WINAPI my_FindFirstFileA(LPCSTR pat, LPWIN32_FIND_DATAA fd)
{
    WCHAR w[MAX_PATH * 2];
    WIN32_FIND_DATAW fw;
    HANDLE h;
    if (!path_a2w(pat, w, MAX_PATH * 2) && !MultiByteToWideChar(CP_ACP, 0, pat, -1, w, MAX_PATH * 2))
        return r_FindFirstFileA(pat, fd);
    h = FindFirstFileW(w, &fw);
    if (h != INVALID_HANDLE_VALUE) fd_w2a(&fw, fd);
    return h;
}
static BOOL WINAPI my_FindNextFileA(HANDLE h, LPWIN32_FIND_DATAA fd)
{
    WIN32_FIND_DATAW fw;
    if (!FindNextFileW(h, &fw)) return FALSE;
    fd_w2a(&fw, fd);
    return TRUE;
}
static void install_fname(HMODULE exe)
{
    r_DeleteFileA = (DeleteFileA_t)patch_iat(exe, "KERNEL32.dll", "DeleteFileA", my_DeleteFileA);
    r_MoveFileA = (MoveFileA_t)patch_iat(exe, "KERNEL32.dll", "MoveFileA", my_MoveFileA);
    r_CreateDirectoryA = (CreateDirectoryA_t)patch_iat(exe, "KERNEL32.dll", "CreateDirectoryA", my_CreateDirectoryA);
    r_SetCurrentDirectoryA = (SetCurrentDirectoryA_t)patch_iat(exe, "KERNEL32.dll", "SetCurrentDirectoryA", my_SetCurrentDirectoryA);
    r_FindFirstFileA = (FindFirstFileA_t)patch_iat(exe, "KERNEL32.dll", "FindFirstFileA", my_FindFirstFileA);
    r_FindNextFileA = (FindNextFileA_t)patch_iat(exe, "KERNEL32.dll", "FindNextFileA", my_FindNextFileA);
    if (!r_DeleteFileA) r_DeleteFileA = DeleteFileA;
    if (!r_MoveFileA) r_MoveFileA = MoveFileA;
    if (!r_CreateDirectoryA) r_CreateDirectoryA = CreateDirectoryA;
    if (!r_SetCurrentDirectoryA) r_SetCurrentDirectoryA = SetCurrentDirectoryA;
    if (!r_FindFirstFileA) r_FindFirstFileA = FindFirstFileA;
    if (!r_FindNextFileA) r_FindNextFileA = FindNextFileA;
}

/* ===================== 取り込み表の差し替え ===================== */
static void *patch_iat(HMODULE m, const char *dll, const char *fn, void *nf)
{
    u8 *base = (u8 *)m;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_DATA_DIRECTORY *dd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    IMAGE_IMPORT_DESCRIPTOR *d;
    if (!dd->VirtualAddress) return 0;
    for (d = (IMAGE_IMPORT_DESCRIPTOR *)(base + dd->VirtualAddress); d->Name; d++) {
        IMAGE_THUNK_DATA *on, *ft;
        if (lstrcmpiA((char *)(base + d->Name), dll)) continue;
        on = (IMAGE_THUNK_DATA *)(base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        ft = (IMAGE_THUNK_DATA *)(base + d->FirstThunk);
        for (; on->u1.AddressOfData; on++, ft++) {
            IMAGE_IMPORT_BY_NAME *ibn;
            DWORD op;
            void *old;
            if (IMAGE_SNAP_BY_ORDINAL(on->u1.Ordinal)) continue;
            ibn = (IMAGE_IMPORT_BY_NAME *)(base + on->u1.AddressOfData);
            if (strcmp((char *)ibn->Name, fn)) continue;
            old = (void *)ft->u1.Function;
            VirtualProtect(&ft->u1.Function, 4, PAGE_READWRITE, &op);
            ft->u1.Function = (DWORD)(size_t)nf;
            VirtualProtect(&ft->u1.Function, 4, op, &op);
            return old;
        }
    }
    return 0;
}

static void put_jmp(u32 at, void *to)
{
    DWORD op;
    VirtualProtect((void *)at, 5, PAGE_EXECUTE_READWRITE, &op);
    *(u8 *)at = 0xE9;
    *(u32 *)(at + 1) = (u32)to - (at + 5);
    VirtualProtect((void *)at, 5, op, &op);
    FlushInstructionCache(GetCurrentProcess(), (void *)at, 5);
}

/* exe ごとの番地 */
typedef struct { const char *name; u32 stamp; u32 flb; const u8 *flb_sig; int sig_len; u32 line_used; u32 rs_call[2]; u32 rs_func; u32 hdr_call, hdr_func; u32 cutbuf; int cutlen; u32 cut[10][2]; } ExeInfo;
static const u8 sig_smax[] = { 0x83, 0xEC, 0x10, 0x8B, 0x44, 0x24, 0x18, 0x53, 0x55 };
static const u8 sig_smac[] = { 0x83, 0xEC, 0x10, 0x8B, 0x44, 0x24, 0x1C, 0x53, 0x8B, 0x5C, 0x24, 0x1C };
static const ExeInfo g_exes[] = {
    { "SMAX", 0x385E91FF, 0x619370, sig_smax, sizeof sig_smax, 0x9B3A9C, { 0x5DC69F, 0x5DC6E4 }, 0x628AF0, 0x5A6AF9, 0x64603F, 0x9B86A0, 7, { { 0x45A959, 1 }, { 0x45A9E4, 1 }, { 0x45AA6F, 1 }, { 0x468A1D, 1 }, { 0x437643, 4 }, { 0x43781D, 6 }, { 0x43793C, 6 }, { 0x437846, 7 }, { 0x437965, 7 } } },
    { "SMAC", 0x3D590CC5, 0x6308F0, sig_smac, sizeof sig_smac, 0x9BBF84, { 0x5F549F, 0x5F54E4 }, 0x6428B0, 0, 0, 0x9C0B88, 5, { { 0x46730D, 1 }, { 0x4673B2, 1 }, { 0x467457, 1 }, { 0x4750D4, 1 }, { 0x4415A8, 4 }, { 0x441908, 6 }, { 0x441B0E, 6 }, { 0x441953, 7 }, { 0x441B59, 7 } } },
};

/*
 * 包み関数は折れ目の直前が空白でないと、空白まで遡る（見つからなければ NULL＝全部入る扱い）。
 * 日本語の折れ目ならそのまま返す。
 */
static char *__cdecl my_rsearch(char *str, char *pos, int ch)
{
    char *p;
    if (!str || !pos || pos == str) return 0;
    if ((u8)pos[0] >= 0xA1 || (u8)pos[-1] >= 0xA1) return pos;
    for (p = pos; p > str; p--)
        if (*p == (char)ch) return p;
    return 0;
}

/*
 * SMAX のセーブは見出し（0x31C バイト）をスタックのまま書き、その中の版（+0x304）が 11 未満だと
 * 古い形式とみなして設定を上書きし、セーブも壊れる。書く前に 0 で埋めて版 12 を入れる
 */
typedef int(__cdecl *FileFeed_t)(void *, int, int, void *);
static FileFeed_t r_hdr_write;
static int __cdecl my_hdr_write(void *buf, int size, int n, void *fp)
{
    if (size == 0x31C && n == 1) {
        if (g_dev) LOG("セーブ見出しの版 %d → 12", *(int *)((u8 *)buf + 0x304));
        memset(buf, 0, 0x31C);
        *(int *)((u8 *)buf + 0x304) = 12;
    }
    return r_hdr_write(buf, size, n, fp);
}

static void put_call(u32 at, void *to)
{
    DWORD op;
    VirtualProtect((void *)at, 5, PAGE_EXECUTE_READWRITE, &op);
    *(u32 *)(at + 1) = (u32)to - (at + 5);
    VirtualProtect((void *)at, 5, op, &op);
    FlushInstructionCache(GetCurrentProcess(), (void *)at, 5);
}

/*
 * ゲームは表示用の文字列を「決まったバイト数」で切る所がある（ボタンの頭文字 M・I、設計工房の略記など）。
 * 日本語の字の途中で切らないよう、切り所が字の途中なら 1 バイト延ばす関数を呼ぶ形に差し替える。
 * 呼び出し口は切り所ごとに小さな踏み台を作る（レジスタと旗は全部残す）
 */
static void __stdcall cut_at(u8 *b, int k)
{
    int i = 0;
    while (i < k && b[i]) {
        if (b[i] >= 0xA1 && b[i + 1] >= 0xA1) i += 2;
        else i++;
    }
    b[i] = 0;
}
static void put_cut(const ExeInfo *ei)
{
    static const u8 smax_op[2] = { 0xC6, 0x05 };
    u8 *pool = (u8 *)VirtualAlloc(0, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    int i;
    if (!pool) return;
    for (i = 0; i < 10; i++) {
        u8 *a = (u8 *)ei->cut[i][0], *t = pool + i * 32;
        int k = (int)ei->cut[i][1];
        DWORD op;
        if (!a) continue;
        if (ei->cutlen == 7) { if (memcmp(a, smax_op, 2) || *(u32 *)(a + 2) != ei->cutbuf + k || a[6] != 0) { LOG("切り所が違う %p", a); continue; } }
        else { if (a[0] != 0xA2 || *(u32 *)(a + 1) != ei->cutbuf + k) { LOG("切り所が違う %p", a); continue; } }
        /* 踏み台: pushfd; pushad; push k; push buf; call cut_at; popad; popfd; ret */
        t[0] = 0x9C; t[1] = 0x60;
        t[2] = 0x68; *(u32 *)(t + 3) = (u32)k;
        t[7] = 0x68; *(u32 *)(t + 8) = ei->cutbuf;
        t[12] = 0xE8; *(u32 *)(t + 13) = (u32)cut_at - ((u32)t + 17);
        t[17] = 0x61; t[18] = 0x9D; t[19] = 0xC3;
        VirtualProtect(a, ei->cutlen, PAGE_EXECUTE_READWRITE, &op);
        a[0] = 0xE8;
        *(u32 *)(a + 1) = (u32)t - ((u32)a + 5);
        if (ei->cutlen == 7) { a[5] = 0x90; a[6] = 0x90; }
        VirtualProtect(a, ei->cutlen, op, &op);
        FlushInstructionCache(GetCurrentProcess(), a, ei->cutlen);
    }
    FlushInstructionCache(GetCurrentProcess(), pool, 4096);
}

/*
 * マルチプレイヤーの接続方法の名前などは DirectPlay（dplayx.dll）が Unicode からシステムの文字コード
 * （Shift_JIS）に直してゲームに渡す。ゲームの中の文字は EUC なので、dplayx の中の変換だけ EUC にする。
 * 日本語を含み、全部 EUC にでき、経路（\ や :）でない文字列だけ。半角カナは全角にする
 */
typedef int(WINAPI *WideCharToMultiByte_t)(UINT, DWORD, LPCWCH, int, LPSTR, int, LPCCH, LPBOOL);
static WideCharToMultiByte_t r_WideCharToMultiByte;
static int WINAPI my_WideCharToMultiByte(UINT cp, DWORD fl, LPCWCH w, int nw, LPSTR a, int na, LPCCH def, LPBOOL used)
{
    WCHAR f[512];
    char e[1024];
    int i, k, nf = 0, o = 0, hi = 0;
    if ((cp == CP_ACP || cp == CP_THREAD_ACP || cp == 932) && w) {
        k = nw < 0 ? lstrlenW(w) + 1 : nw;
        if (k > 0 && k < 500) {
            for (i = 0; i < k; i++) {
                if (w[i] == 0x5C || w[i] == ':') { hi = 0; break; }
                if (w[i] >= 0x80) hi = 1;
            }
            init_u2e();
            if (hi && g_u2e) {
                for (i = 0; i < k && nf < 511; ) {
                    int j = i, m;
                    while (j < k && w[j] >= 0xFF61 && w[j] <= 0xFF9F) j++;
                    if (j == i) { f[nf++] = w[i++]; continue; }
                    m = LCMapStringW(LOCALE_SYSTEM_DEFAULT, LCMAP_FULLWIDTH, w + i, j - i, f + nf, 511 - nf);
                    if (m <= 0) { hi = 0; break; }
                    nf += m; i = j;
                }
                for (i = 0; hi && i < nf; i++) {
                    WCHAR c = f[i];
                    if (c < 0x80) e[o++] = (char)c;
                    else if (g_u2e[c]) { e[o++] = (char)(g_u2e[c] >> 8); e[o++] = (char)(g_u2e[c] & 0xFF); }
                    else hi = 0;
                }
                if (hi) {
                    if (used) *used = FALSE;
                    if (na == 0) return o;
                    if (o > na) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
                    memcpy(a, e, o);
                    return o;
                }
            }
        }
    }
    return r_WideCharToMultiByte(cp, fl, w, nw, a, na, def, used);
}
static void install_dplay(void)
{
    HMODULE d = GetModuleHandleA("dplayx.dll");
    if (d) r_WideCharToMultiByte = (WideCharToMultiByte_t)patch_iat(d, "KERNEL32.dll", "WideCharToMultiByte", my_WideCharToMultiByte);
    if (!r_WideCharToMultiByte) r_WideCharToMultiByte = WideCharToMultiByte;
}

static void install(void)
{
    HMODULE exe = GetModuleHandleA(0);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)((u8 *)exe + ((IMAGE_DOS_HEADER *)exe)->e_lfanew);
    const ExeInfo *ei = 0;
    int i;
    char path[MAX_PATH];

    GetModuleFileNameA(exe, path, MAX_PATH);
    for (i = 0; i < (int)(sizeof g_exes / sizeof g_exes[0]); i++)
        if (nt->FileHeader.TimeDateStamp == g_exes[i].stamp) { ei = &g_exes[i]; break; }
    LOG("exe %s stamp %08X -> %s", path, nt->FileHeader.TimeDateStamp, ei ? ei->name : "不明");
    if (!ei) return; /* 知らない exe（facedit など）には何もしない */
    if (memcmp((void *)ei->flb, ei->flb_sig, ei->sig_len)) { LOG("折り返し関数が見つからない"); return; }

    init_euc();
    g_mdc = CreateCompatibleDC(0);
    if (ei->hdr_call) {
        u32 a = ei->hdr_call;
        if (*(u8 *)a == 0xE8 && a + 5 + *(int *)(a + 1) == ei->hdr_func) {
            r_hdr_write = (FileFeed_t)ei->hdr_func;
            put_call(a, (void *)my_hdr_write);
        } else LOG("セーブ見出しの呼び出しが違う %08x", a);
    }
    put_cut(ei);
#ifdef SMACJP_TEST
    {
        char ev[16] = "";
        int off;
        GetEnvironmentVariableA("SMACJP_OFF", ev, sizeof ev);
        off = atoi(ev);
        LOG("SMACJP_OFF=%d", off);
        if (off & 1) { r_CreateFontIndirectA = CreateFontIndirectA; r_TextOutA = TextOutA; r_GetTextExtentPoint32A = GetTextExtentPoint32A; }
        else {
            r_CreateFontIndirectA = (CreateFontIndirectA_t)patch_iat(exe, "GDI32.dll", "CreateFontIndirectA", my_CreateFontIndirectA);
            r_DeleteObject = (DeleteObject_t)patch_iat(exe, "GDI32.dll", "DeleteObject", my_DeleteObject);
            r_TextOutA = (TextOutA_t)patch_iat(exe, "GDI32.dll", "TextOutA", my_TextOutA);
            r_GetTextExtentPoint32A = (GetTextExtentPoint32A_t)patch_iat(exe, "GDI32.dll", "GetTextExtentPoint32A", my_GetTextExtentPoint32A);
        }
        if (!(off & 2)) {
            r_CharUpperA = (CharUpperA_t)patch_iat(exe, "USER32.dll", "CharUpperA", my_CharUpperA);
            r_CharLowerA = (CharUpperA_t)patch_iat(exe, "USER32.dll", "CharLowerA", my_CharLowerA);
        }
        if (!(off & 4)) r_CreateFileA = (CreateFileA_t)patch_iat(exe, "KERNEL32.dll", "CreateFileA", my_CreateFileA);
        if (!(off & 4)) install_fname(exe);
        if (!(off & 4)) install_dplay();
        if (!r_DeleteObject) r_DeleteObject = DeleteObject;
        if (!r_CharUpperA) r_CharUpperA = CharUpperA;
        if (!r_CharLowerA) r_CharLowerA = CharLowerA;
        if (!r_CreateFileA) r_CreateFileA = CreateFileA;
        g_line_used = (int *)ei->line_used;
        if (!(off & 8)) put_jmp(ei->flb, (void *)my_find_line_break);
        if (!(off & 16)) for (i = 0; i < 2; i++) {
            u32 a = ei->rs_call[i];
            if (*(u8 *)a == 0xE8 && a + 5 + *(int *)(a + 1) == ei->rs_func) put_call(a, (void *)my_rsearch);
        }
        smacjp_build_cache(g_self, g_cachedir, LOG);
        LOG("取り付け完了（試験版 %s）cache=%s", ei->name, g_cachedir);
        return;
    }
#endif
    r_CreateFontIndirectA = (CreateFontIndirectA_t)patch_iat(exe, "GDI32.dll", "CreateFontIndirectA", my_CreateFontIndirectA);
    r_DeleteObject = (DeleteObject_t)patch_iat(exe, "GDI32.dll", "DeleteObject", my_DeleteObject);
    r_TextOutA = (TextOutA_t)patch_iat(exe, "GDI32.dll", "TextOutA", my_TextOutA);
    r_GetTextExtentPoint32A = (GetTextExtentPoint32A_t)patch_iat(exe, "GDI32.dll", "GetTextExtentPoint32A", my_GetTextExtentPoint32A);
    r_CharUpperA = (CharUpperA_t)patch_iat(exe, "USER32.dll", "CharUpperA", my_CharUpperA);
    r_CharLowerA = (CharUpperA_t)patch_iat(exe, "USER32.dll", "CharLowerA", my_CharLowerA);
    r_CreateFileA = (CreateFileA_t)patch_iat(exe, "KERNEL32.dll", "CreateFileA", my_CreateFileA);
    install_fname(exe);
    install_dplay();
    if (!r_CreateFontIndirectA) r_CreateFontIndirectA = CreateFontIndirectA;
    if (!r_DeleteObject) r_DeleteObject = DeleteObject;
    if (!r_TextOutA) r_TextOutA = TextOutA;
    if (!r_GetTextExtentPoint32A) r_GetTextExtentPoint32A = GetTextExtentPoint32A;
    if (!r_CharUpperA) r_CharUpperA = CharUpperA;
    if (!r_CharLowerA) r_CharLowerA = CharLowerA;
    if (!r_CreateFileA) r_CreateFileA = CreateFileA;
    g_line_used = (int *)ei->line_used;
    put_jmp(ei->flb, (void *)my_find_line_break);
    for (i = 0; i < 2; i++) {
        u32 a = ei->rs_call[i];
        if (*(u8 *)a == 0xE8 && a + 5 + *(int *)(a + 1) == ei->rs_func) put_call(a, (void *)my_rsearch);
        else LOG("遡りの呼び出しが違う %08x", a);
    }
    smacjp_build_cache(g_self, g_cachedir, LOG);
    LOG("取り付け完了（%s）cache=%s", ei->name, g_cachedir);
}

/* ===================== winmm の転送 ===================== */
#include "winmm_exports.h"
#define DECL(n) static FARPROC p_##n;
WINMM_FUNCS(DECL)
static void load_winmm(void)
{
    char path[MAX_PATH];
    HMODULE w;
    GetSystemDirectoryA(path, MAX_PATH);
    lstrcatA(path, "\\winmm.dll");
    w = LoadLibraryA(path);
    if (!w) return;
#define GETP(n) p_##n = GetProcAddress(w, #n);
    WINMM_FUNCS(GETP)
}
#define THUNK(n) __declspec(naked) void ex_##n(void) { __asm { jmp dword ptr [p_##n] } }
WINMM_FUNCS(THUNK)

#ifdef SMACJP_TEST
#include "testctl.inc"
#endif

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID r)
{
    (void)r;
    if (reason == DLL_PROCESS_ATTACH) {
        char *p;
        DWORD at;
        g_self = h;
        DisableThreadLibraryCalls(h);
        InitializeCriticalSection(&g_cs);
        load_winmm();
        GetModuleFileNameA(0, g_gamedir, MAX_PATH);
        p = strrchr(g_gamedir, '\\');
        if (p) p[1] = 0;
        wsprintfA(g_devdir, "%sSMACJP\\", g_gamedir);
        at = GetFileAttributesA(g_devdir);
        g_dev = at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY);
        if (g_dev) {
            char lp[MAX_PATH];
            wsprintfA(lp, "%sdebug.txt", g_devdir);
            g_log = fopen(lp, "a");
        }
        install();
#ifdef SMACJP_TEST
        ctl_start();
#endif
    }
    return TRUE;
}
