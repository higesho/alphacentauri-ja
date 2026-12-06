/*
 * 訳の組み立て
 *  DLL の資源（RCDATA 1）に入れた差分（'SMJZ' + LZNT1 で縮めた 'SMJP'）を広げ、
 *  ゲームのフォルダの元の txt に当てて %LOCALAPPDATA%\SMACJP\<差分の CRC>\ に書く。
 *  元の txt が想定と違う（CRC が合わない）ファイルは書かず、置き場からも消す（そのファイルは英語のまま）。
 *
 *  差分の形（little endian）:
 *    'SMJP' u32 版 u32 ファイル数
 *    各ファイル: u8 名前の長さ + 名前, u32 元の大きさ, u32 元の CRC32, u32 塊の数
 *      各塊: u32 開始行, u32 消す行数, u32 足す行数, 各行（u16 長さ + バイト列）
 */
typedef LONG(NTAPI *RtlDecompressBuffer_t)(USHORT, PUCHAR, ULONG, PUCHAR, ULONG, PULONG);

static unsigned g_crctab[256];
static unsigned crc32_buf(const unsigned char *p, size_t n)
{
    unsigned c = 0xFFFFFFFFu;
    size_t i;
    if (!g_crctab[1]) {
        unsigned k, j, v;
        for (k = 0; k < 256; k++) {
            v = k;
            for (j = 0; j < 8; j++) v = (v & 1) ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            g_crctab[k] = v;
        }
    }
    for (i = 0; i < n; i++) c = g_crctab[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static unsigned char *read_whole(const char *path, DWORD *size)
{
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    DWORD sz, got = 0;
    unsigned char *b;
    if (h == INVALID_HANDLE_VALUE) return 0;
    sz = GetFileSize(h, 0);
    b = (unsigned char *)malloc(sz + 1);
    if (b && !ReadFile(h, b, sz, &got, 0)) got = 0;
    CloseHandle(h);
    if (!b || got != sz) { free(b); return 0; }
    *size = sz;
    return b;
}

static int write_whole(const char *path, const unsigned char *p, DWORD n)
{
    char tmp[MAX_PATH + 8];
    HANDLE h;
    DWORD w = 0;
    wsprintfA(tmp, "%s.tmp", path);
    h = CreateFileA(tmp, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (h == INVALID_HANDLE_VALUE) return 0;
    WriteFile(h, p, n, &w, 0);
    CloseHandle(h);
    if (w != n) { DeleteFileA(tmp); return 0; }
    return MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING) != 0;
}

typedef struct { const unsigned char *p; unsigned n; } Span;

/* 元のファイルに差分を当てる。成功で 1 */
static int apply_file(const unsigned char *orig, DWORD osz, const unsigned char **pp, const unsigned char *end,
                      unsigned nchunks, unsigned char **out, DWORD *outsz)
{
    const unsigned char *p = *pp;
    const char *nl = "\n";
    int nll = 1;
    Span *ln = 0;
    unsigned nlines = 0, cap = 0, c;
    DWORD i0, start = 0;
    size_t total = 0, pos = 0;
    unsigned char *o;
    const unsigned char *q;

    /* 改行は \r\n があればそれ、なければ \n（組み立て側と同じ） */
    for (i0 = 0; i0 + 1 < osz; i0++)
        if (orig[i0] == '\r' && orig[i0 + 1] == '\n') { nl = "\r\n"; nll = 2; break; }
    for (i0 = 0;; ) {
        DWORD e = i0;
        while (e + nll <= osz && memcmp(orig + e, nl, nll)) e++;
        if (nlines == cap) { cap = cap ? cap * 2 : 1024; ln = (Span *)realloc(ln, cap * sizeof(Span)); if (!ln) return 0; }
        if (e + nll > osz) { ln[nlines].p = orig + i0; ln[nlines].n = osz - i0; nlines++; break; }
        ln[nlines].p = orig + i0; ln[nlines].n = e - i0; nlines++;
        i0 = e + nll;
    }
    /* 大きさの見積もり: 元 + 足す行 */
    q = p;
    total = osz + 16;
    for (c = 0; c < nchunks; c++) {
        unsigned add, k;
        if (q + 12 > end) { free(ln); return 0; }
        add = *(unsigned *)(q + 8);
        q += 12;
        for (k = 0; k < add; k++) {
            unsigned l;
            if (q + 2 > end) { free(ln); return 0; }
            l = *(unsigned short *)q;
            q += 2 + l;
            total += l + nll;
        }
    }
    if (q > end) { free(ln); return 0; }
    o = (unsigned char *)malloc(total);
    if (!o) { free(ln); return 0; }
    {
        int first = 1;
#define EMIT(ptr, len) do { if (!first) { memcpy(o + pos, nl, nll); pos += nll; } first = 0; memcpy(o + pos, (ptr), (len)); pos += (len); } while (0)
        unsigned li = 0;
        for (c = 0; c < nchunks; c++) {
            unsigned s = *(unsigned *)(p + 0), del = *(unsigned *)(p + 4), add = *(unsigned *)(p + 8), k;
            p += 12;
            if (s < li || s + del > nlines) { free(o); free(ln); return 0; }
            for (; li < s; li++) EMIT(ln[li].p, ln[li].n);
            for (k = 0; k < add; k++) {
                unsigned l = *(unsigned short *)p;
                EMIT(p + 2, l);
                p += 2 + l;
            }
            li += del;
        }
        for (; li < nlines; li++) EMIT(ln[li].p, ln[li].n);
#undef EMIT
    }
    (void)start;
    free(ln);
    *pp = p;
    *out = o;
    *outsz = (DWORD)pos;
    return 1;
}

/* フォルダを中身ごと消す */
static void del_tree(const char *dir)
{
    char pat[MAX_PATH * 2];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    wsprintfA(pat, "%s\\*", dir);
    h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            char fp[MAX_PATH * 2];
            if (!lstrcmpA(fd.cFileName, ".") || !lstrcmpA(fd.cFileName, "..")) continue;
            wsprintfA(fp, "%s\\%s", dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) del_tree(fp);
            else DeleteFileA(fp);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryA(dir);
}

/* 置き場の古い版（今の CRC 以外のフォルダ）を消す */
static void remove_old_caches(const char *root, const char *keep)
{
    char pat[MAX_PATH * 2];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    wsprintfA(pat, "%s\\*", root);
    h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        char sub[MAX_PATH * 2];
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.') continue;
        if (!lstrcmpiA(fd.cFileName, keep) || lstrlenA(fd.cFileName) != 8) continue;
        wsprintfA(sub, "%s\\%s", root, fd.cFileName);
        del_tree(sub);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

/* 名前が .txt で終わるか（それ以外はバイトの差分） */
static int is_txt_name(const char *n)
{
    int l = lstrlenA(n);
    return l > 4 && !lstrcmpiA(n + l - 4, ".txt");
}

/* バイトの差分を当てる（塊: 開始バイト・消すバイト数・足す塊の数＋各塊 u16 長さ＋中身）。成功で 1 */
static int apply_bin(const unsigned char *orig, DWORD osz, const unsigned char **pp, const unsigned char *end,
                     unsigned nchunks, unsigned char **out, DWORD *outsz)
{
    const unsigned char *p = *pp, *q = p;
    size_t total = osz + 16, pos = 0;
    unsigned c, k;
    DWORD li = 0;
    unsigned char *o;
    for (c = 0; c < nchunks; c++) {
        unsigned add;
        if (q + 12 > end) return 0;
        add = *(unsigned *)(q + 8);
        q += 12;
        for (k = 0; k < add; k++) {
            if (q + 2 > end) return 0;
            total += *(unsigned short *)q;
            q += 2 + *(unsigned short *)q;
        }
    }
    if (q > end) return 0;
    o = (unsigned char *)malloc(total);
    if (!o) return 0;
    for (c = 0; c < nchunks; c++) {
        unsigned s = *(unsigned *)(p + 0), del = *(unsigned *)(p + 4), add = *(unsigned *)(p + 8);
        p += 12;
        if (s < li || s + del > osz) { free(o); return 0; }
        memcpy(o + pos, orig + li, s - li); pos += s - li;
        for (k = 0; k < add; k++) {
            unsigned l = *(unsigned short *)p;
            memcpy(o + pos, p + 2, l); pos += l;
            p += 2 + l;
        }
        li = s + del;
    }
    memcpy(o + pos, orig + li, osz - li); pos += osz - li;
    *pp = p;
    *out = o;
    *outsz = (DWORD)pos;
    return 1;
}

/* 置き場の中の途中のフォルダを作る（name は置き場からの相対パス） */
static void make_dirs_for(const char *dir, const char *name)
{
    char p[MAX_PATH * 2];
    int i, l = lstrlenA(dir);
    lstrcpyA(p, dir);
    for (i = 0; name[i] && l + i < (int)sizeof p - 1; i++) {
        if (name[i] == '\\') { p[l + i] = 0; CreateDirectoryA(p, 0); }
        p[l + i] = name[i];
    }
}

static void smacjp_build_cache(HMODULE self, char *out, void (*log)(const char *, ...))
{
    HRSRC r;
    HGLOBAL g;
    const unsigned char *z, *p, *end;
    DWORD zs, rawlen, rawcrc, nfiles, f;
    unsigned char *raw;
    ULONG got = 0;
    RtlDecompressBuffer_t dec;
    char dir[MAX_PATH], base[MAX_PATH];
    int ok = 0, skip = 0;

    out[0] = 0;
    r = FindResourceA(self, MAKEINTRESOURCEA(1), (LPCSTR)RT_RCDATA);
    if (!r) { log("訳の資源がない"); return; }
    g = LoadResource(self, r);
    z = (const unsigned char *)LockResource(g);
    zs = SizeofResource(self, r);
    if (!z || zs < 12 || memcmp(z, "SMJZ", 4)) { log("訳の資源が壊れている"); return; }
    rawlen = *(DWORD *)(z + 4);
    rawcrc = *(DWORD *)(z + 8);
    dec = (RtlDecompressBuffer_t)GetProcAddress(GetModuleHandleA("ntdll.dll"), "RtlDecompressBuffer");
    if (!dec) return;
    raw = (unsigned char *)malloc(rawlen + 16);
    if (!raw) return;
    if (dec(2, raw, rawlen, (PUCHAR)(z + 12), zs - 12, &got) < 0 || got != rawlen || crc32_buf(raw, rawlen) != rawcrc) {
        log("訳の展開に失敗 (%lu/%lu)", got, rawlen);
        free(raw);
        return;
    }
    if (memcmp(raw, "SMJP", 4)) { free(raw); return; }

    /* 置き場 */
    if (!GetEnvironmentVariableA("LOCALAPPDATA", base, MAX_PATH) && !GetTempPathA(MAX_PATH, base)) { free(raw); return; }
    {
        int l = lstrlenA(base);
        if (l && base[l - 1] == '\\') base[l - 1] = 0;
    }
    wsprintfA(dir, "%s\\SMACJP", base);
    CreateDirectoryA(dir, 0);
    {
        char keep[16];
        wsprintfA(keep, "%08lx", rawcrc);
        remove_old_caches(dir, keep);
    }
    wsprintfA(dir, "%s\\SMACJP\\%08lx\\", base, rawcrc);
    CreateDirectoryA(dir, 0);

    nfiles = *(DWORD *)(raw + 8);
    p = raw + 12;
    end = raw + rawlen;
    for (f = 0; f < nfiles && p < end; f++) {
        char name[256], src[MAX_PATH * 2], dst[MAX_PATH * 2];
        unsigned nl = *p++, osz, ocrc, nch;
        unsigned char *orig, *res;
        DWORD sz = 0, rsz = 0;
        memcpy(name, p, nl); name[nl] = 0; p += nl;
        osz = *(unsigned *)p; ocrc = *(unsigned *)(p + 4); nch = *(unsigned *)(p + 8);
        p += 12;
        wsprintfA(src, "%s%s", g_gamedir, name);
        wsprintfA(dst, "%s%s", dir, name);
        orig = read_whole(src, &sz);
        if (!orig || sz != osz || crc32_buf(orig, sz) != ocrc) {
            /* 元が違う: このファイルは当てない（差分は読み飛ばす） */
            unsigned c, k;
            for (c = 0; c < nch; c++) {
                unsigned add = *(unsigned *)(p + 8);
                p += 12;
                for (k = 0; k < add; k++) p += 2 + *(unsigned short *)p;
            }
            DeleteFileA(dst);
            log("元のファイルが違うので英語のまま: %s", name);
            free(orig);
            skip++;
            continue;
        }
        make_dirs_for(dir, name);
        if (!(is_txt_name(name) ? apply_file(orig, sz, &p, end, nch, &res, &rsz) : apply_bin(orig, sz, &p, end, nch, &res, &rsz))) {
            free(orig);
            log("差分を当てられない: %s", name);
            break;
        }
        {
            /* 同じ中身がもうあれば書かない */
            DWORD csz = 0;
            unsigned char *cur = read_whole(dst, &csz);
            if (!cur || csz != rsz || memcmp(cur, res, rsz)) write_whole(dst, res, rsz);
            free(cur);
        }
        free(res);
        free(orig);
        ok++;
    }
    free(raw);
    lstrcpyA(out, dir);
    log("訳の組み立て: %d 本、英語のまま %d 本 → %s", ok, skip, dir);
}
