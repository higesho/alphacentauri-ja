# 訳を当てて日本語の txt（EUC-JP）を組み立てる
#   python build.py            … testgame/SMACJP/txt に書く（開発用）
#   python build.py --patch    … 配布用の差分（patch.bin）も作る
import json, os, re, sys, struct, zlib, hashlib, glob

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # ゲームのフォルダ（jp_work/tools の 2 つ上）
WORK = os.path.join(ROOT, 'jp_work')
TR = os.path.join(WORK, 'translation')
DEV_OUT = os.path.join(WORK, 'testgame', 'SMACJP', 'txt')
MAXB = 110  # 1 行の上限（段落を分ける長さ。ゲームの中に 1 行を小さな置き場に写す所があるので原文並みにする）

def load_tsv(p):
    d = {}
    if not os.path.exists(p): return d
    for l in open(p, encoding='utf-8'):
        l = l.rstrip('\r\n')
        if not l or l.startswith('#'): continue
        if '\t' not in l: continue
        a, b = l.split('\t', 1)
        d[a] = b
    return d

def load_translations():
    """id -> 訳。translation/ja/*.tsv（id<TAB>訳）と用語集"""
    units = json.load(open(os.path.join(TR, 'units.json'), encoding='utf-8'))
    names = load_tsv(os.path.join(TR, 'glossary_names.tsv'))
    ja = {}
    for p in sorted(glob.glob(os.path.join(TR, 'ja', '*.tsv'))):
        for k, v in load_tsv(p).items():
            ja[k] = v
    fix = load_tsv(os.path.join(TR, 'ja_fix.tsv'))  # 手直し（id か英文で引く）
    byid = {}
    for u in units:
        t = None
        if u['kind'] == 'name':
            t = names.get(u.get('cat', '') + ':' + u['en'], names.get(u['en']))
        if t is None:
            t = ja.get(u['id'])
        if u['id'] in fix: t = fix[u['id']]
        elif u['en'] in fix: t = fix[u['en']]
        if t is not None:
            byid[u['id']] = t
    return units, names, byid

def read_lines(fn):
    b = open(os.path.join(ROOT, fn), 'rb').read()
    t = b.decode('cp1252', errors='replace')
    nl = '\r\n' if '\r\n' in t else '\n'
    return t.split(nl), nl, b

def is_jp(ch):
    return ord(ch) >= 0x3000

def split_ja(text, maxb=MAXB):
    """日本語の段落を行に分ける。分け目は日本語の字と字の間だけ（つなぐときの空白が見えない）。
    $<...> と {...} の中では切らない"""
    out = []
    cur = ''
    depth = brace = 0
    for i, ch in enumerate(text):
        cur += ch
        if text[i - 1:i + 1] == '$<': depth += 1
        elif ch == '>' and depth: depth -= 1
        elif ch == '{': brace += 1
        elif ch == '}' and brace: brace -= 1
        if (len(cur.encode('euc_jp', errors='replace')) >= maxb and depth == 0
                and i + 1 < len(text) and is_jp(ch) and is_jp(text[i + 1])):
            out.append(cur); cur = ''
    if cur: out.append(cur)
    return out

def enc(s, where):
    try:
        return s.encode('euc_jp')
    except UnicodeEncodeError as e:
        bad = s[e.start:e.end]
        raise SystemExit('EUC-JP にできない字 %r: %s' % (bad, where))

FIX_CHARS = str.maketrans({'～': '〜', '－': '−', '―': '─', '‐': '-', '•': '・', '’': "'", '‘': "'", '“': '"', '”': '"',
                           '…': '…', '\u00a0': ' ', '♪': '〜', '①': '1', '②': '2', '③': '3', 'ⅰ': 'i'})

def norm(t):
    t = t.translate(FIX_CHARS)
    return t

# 選択肢の節: 台本の txt で #xs も #caption もない節。ゲームは行の番号で引くので 1 行 1 件のまま
MENU_FILES = {'script.txt', 'xscript.txt', 'alieniscript.txt', 'alienuscript.txt'}
# 選択肢の節でも本当の段落（行の数が変わってもよい）
MENU_PARA_OK = {'#ENDPACT2', '#CITIZEN2', '#SOCIAL1CAT2PACT3', '#SAT0', '#SAT1', '#WEGETSHARETECH'}

def _load_menu_lines():
    d = {}
    p = os.path.join(TR, 'menu_lines.tsv')
    for l in open(p, encoding='utf-8'):
        l = l.rstrip('\r\n')
        if not l or l.startswith('#') or '\t' not in l: continue
        a = l.split('\t')
        d[a[0]] = a[1:]
    return d
MENU_LINES = _load_menu_lines()

# 行のまとまりごとの置き換え（1 行目の原文 -> (行の数, 訳)）
def _load_spans():
    d = {}
    p = os.path.join(TR, 'span_fix.tsv')
    if not os.path.exists(p): return d
    for l in open(p, encoding='utf-8'):
        l = l.rstrip('\r\n')
        if not l or l.startswith('#') or '\t' not in l: continue
        a, n, t = l.split('\t')
        d[a.strip()] = (int(n), t)
    return d
SPANS = _load_spans()

def apply_spans(fn, lines, res):
    """置き換えた行の集合を返す"""
    claimed = set()
    for i, l in enumerate(lines):
        sp = SPANS.get(l.strip())
        if not sp: continue
        n, ja = sp
        ja = norm(ja).strip()
        pre = ''
        if ja.startswith('^'): pre, ja = '^', ja[1:]
        parts = split_ja(ja)
        parts[0] = pre + parts[0]
        res[i] = parts
        for k in range(i + 1, i + n):
            res[k] = []
        claimed.update(range(i, i + n))
    return claimed

def menu_flags(fn, lines):
    flags = [False] * len(lines)
    if os.path.basename(fn).lower() not in MENU_FILES:
        return flags
    sec = ''
    popup = True
    for i, l in enumerate(lines):
        s = l.strip()
        if re.match(r'^#[A-Z0-9_]', s):
            sec = s.split()[0]; popup = False
        elif re.match(r'^#(xs|caption)\b', s):
            popup = True
        flags[i] = bool(sec) and not popup and sec not in MENU_PARA_OK
    return flags

def build(write_dev=True):
    units, names, byid = load_translations()
    layout = json.load(open(os.path.join(TR, 'layout.json'), encoding='utf-8'))
    uid = {u['id']: u for u in units}
    out_files = {}
    missing = 0
    used_spans = set()
    for fn, L in layout.items():
        lines, nl, raw = read_lines(fn)
        res = [None] * len(lines)  # 行ごとの置き換え（None は元のまま、list は複数行）
        menu = menu_flags(fn, lines)
        claimed = apply_spans(fn, lines, res)
        used_spans.update(lines[i].strip() for i in claimed if lines[i].strip() in SPANS)
        for op in L['ops']:
            t = op['t']
            if t == 'lit':
                continue
            own = op.get('lines') or [op['i']]
            if claimed.intersection(own):
                if not claimed.issuperset(own):
                    raise SystemExit('span_fix.tsv のまとまりが段落の途中で切れている: %s 行 %d' % (fn, own[0] + 1))
                continue
            if t == 'para':
                ja = byid.get(op['id'])
                if ja is None: missing += 1; continue
                ja = norm(ja).strip()
                if menu[op['lines'][0]]:
                    # 選択肢の節は 1 行 1 件。行の数を変えない
                    n = len(op['lines'])
                    if op['id'] in MENU_LINES:
                        parts = [norm(x).strip() for x in MENU_LINES[op['id']]]
                        if len(parts) != n:
                            raise SystemExit('menu_lines.tsv の行の数が原文と違う: %s %s' % (op['id'], fn))
                    elif n == 1:
                        parts = [ja]
                    else:
                        raise SystemExit('選択肢の節の段落に行分けがない（menu_lines.tsv に足す）: %s %s 行 %d' % (op['id'], fn, op['lines'][0] + 1))
                    parts[0] = op['prefix'] + parts[0]
                    for k, x in zip(op['lines'], parts):
                        res[k] = [x]
                    continue
                parts = split_ja(ja)
                parts[0] = op['prefix'] + parts[0]
                res[op['lines'][0]] = parts
                for k in op['lines'][1:]:
                    res[k] = []
                continue
            if t == 'item' or t == 'rest':
                ja = byid.get(op['id'])
                if ja is None: missing += 1; continue
                ja = norm(ja)
                if t == 'item':
                    res[op['i']] = [op['pre'] + ja + op['post']]
                else:
                    res[op['i']] = [op['head'] + ja + op['post']]
                continue
            if t == 'fields':
                parts = lines[op['i']].split(',')
                changed = False
                for f, id_, star in op['ops']:
                    ja = byid.get(id_)
                    if ja is None: missing += 1; continue
                    ja = norm(ja).replace(',', '、')
                    m = re.match(r'^(\s*)(.*?)(\s*)$', parts[f])
                    parts[f] = m.group(1) + star + ja + m.group(3)
                    changed = True
                if op.get('ref'):
                    for fs, kind in op['ref'].items():
                        f = int(fs)
                        if f >= len(parts): continue
                        m = re.match(r'^(\s*)(.*?)(\s*)$', parts[f])
                        en = m.group(2)
                        t = names.get(kind + ':' + en, names.get(en))
                        if t is not None:
                            parts[f] = m.group(1) + t.replace(',', '、') + m.group(3)
                            changed = True
                if changed:
                    res[op['i']] = [','.join(parts)]
                continue
        # 項目として取り出していない行の手直し（社会工学の「未来社会: None」）
        if os.path.basename(fn).lower() in ('alpha.txt', 'alphax.txt'):
            sec = ''
            for i, l in enumerate(lines):
                if l.startswith('#'): sec = l.split()[0]
                if sec == '#SOCIO' and res[i] is None and re.match(r'^None,\s+None,', l):
                    res[i] = ['なし,' + l[len('None,'):]]
                # 時間制限の「None」（制限なし）は表示される名前
                if sec == '#TIMECONTROLS' and res[i] is None and re.match(r'^None,', l):
                    res[i] = ['なし,' + l[len('None,'):]]
        # 変えない行は元のバイトのまま、変えた行は EUC-JP（配布用の差分の当て方と同じ）
        raw_lines = raw.split(nl.encode('ascii'))
        assert len(raw_lines) == len(lines), fn
        new = []
        for i, l in enumerate(lines):
            if res[i] is None: new.append(raw_lines[i])
            else:
                for x in res[i]:
                    b = enc(x, fn)
                    if len(b) > 500: print('長すぎる行', fn, i, len(b))
                    new.append(b)
        data = nl.encode('ascii').join(new)
        out_files[fn] = (raw, lines, res, nl, data)
    unused = set(SPANS) - used_spans
    if unused:
        raise SystemExit('span_fix.tsv の 1 行目が原文に見つからない: %s' % ' / '.join(sorted(unused))[:300])
    # シナリオの SC（名前を日本語に）
    import sc_tr
    bins, miss = sc_tr.build_all(units, byid, log=lambda s: None)
    if miss:
        raise SystemExit('SC の訳がない名前: %s' % ', '.join(miss[:20]))
    if write_dev:
        os.makedirs(DEV_OUT, exist_ok=True)
        for fn, (raw, lines, res, nl, data) in out_files.items():
            os.makedirs(os.path.dirname(os.path.join(DEV_OUT, fn)), exist_ok=True)
            open(os.path.join(DEV_OUT, fn), 'wb').write(data)
        for fn, (raw, new) in bins.items():
            os.makedirs(os.path.dirname(os.path.join(DEV_OUT, fn)), exist_ok=True)
            open(os.path.join(DEV_OUT, fn), 'wb').write(new)
    print('files', len(out_files), 'sc', len(bins), 'missing', missing, 'translated', len(byid), '/', len(units))
    return out_files, bins

# ---- 配布用の差分 ----
# 形式（すべて little endian）:
#   'SMJP' u32 版 u32 ファイル数
#   各ファイル: 名前(u8 長さ + 文字) u32 元の大きさ u32 元の CRC32 u32 塊の数
#     各塊: u32 開始行 u32 消す行数 u32 足す行数 + 各行(u16 長さ + EUC-JP)
#   .txt 以外（シナリオの SC）は塊がバイト単位: u32 開始バイト u32 消すバイト数 u32 1 + (u16 長さ + 中身)
def bin_chunks(raw, new):
    assert len(raw) == len(new)
    chunks = []
    i = 0
    n = len(raw)
    while i < n:
        if raw[i] == new[i]: i += 1; continue
        j = i
        same = 0
        k = i
        while k < n and same < 8:
            if raw[k] == new[k]: same += 1
            else: same = 0; j = k + 1
            k += 1
        chunks.append((i, j - i, [new[i:j]]))
        i = j
    return chunks

def make_patch(out_files, bins={}):
    body = bytearray()
    body += b'SMJP' + struct.pack('<II', 1, len(out_files) + len(bins))
    for fn, (raw, new) in sorted(bins.items()):
        chunks = bin_chunks(raw, new)
        nb = fn.encode('ascii')
        body += struct.pack('<B', len(nb)) + nb + struct.pack('<III', len(raw), zlib.crc32(raw) & 0xffffffff, len(chunks))
        for s, n, add in chunks:
            body += struct.pack('<III', s, n, len(add))
            for b in add:
                assert len(b) < 65536
                body += struct.pack('<H', len(b)) + b
    for fn, (raw, lines, res, nl, data) in sorted(out_files.items()):
        chunks = []
        i = 0
        while i < len(lines):
            if res[i] is None: i += 1; continue
            j = i
            add = []
            while j < len(lines) and res[j] is not None:
                add.extend(res[j]); j += 1
            chunks.append((i, j - i, add))
            i = j
        nb = fn.encode('ascii')
        body += struct.pack('<B', len(nb)) + nb + struct.pack('<III', len(raw), zlib.crc32(raw) & 0xffffffff, len(chunks))
        for s, n, add in chunks:
            body += struct.pack('<III', s, n, len(add))
            for l in add:
                e = l.encode('euc_jp')
                body += struct.pack('<H', len(e)) + e
    return bytes(body)

def lznt1(data):
    import ctypes
    nt = ctypes.windll.ntdll
    ws = ctypes.c_ulong(); fs = ctypes.c_ulong()
    nt.RtlGetCompressionWorkSpaceSize(0x102, ctypes.byref(ws), ctypes.byref(fs))
    work = ctypes.create_string_buffer(ws.value)
    out = ctypes.create_string_buffer(len(data) + 4096)
    fin = ctypes.c_ulong()
    r = nt.RtlCompressBuffer(0x102, data, len(data), out, len(out), 4096, ctypes.byref(fin), work)
    if r != 0: raise SystemExit('RtlCompressBuffer %x' % (r & 0xffffffff))
    return out.raw[:fin.value]

if __name__ == '__main__':
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    of, bins = build(write_dev=True)
    if '--patch' in sys.argv:
        p = make_patch(of, bins)
        c = lznt1(p)
        dst = os.path.join(WORK, 'dll', 'patch.bin')
        open(dst, 'wb').write(struct.pack('<4sII', b'SMJZ', len(p), zlib.crc32(p) & 0xffffffff) + c)
        print('patch', len(p), '->', len(c), hashlib.sha1(p).hexdigest()[:12])
