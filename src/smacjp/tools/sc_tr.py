# シナリオの SC（セーブと同じ形）の中の名前を日本語（EUC-JP）にする
#   勢力（MFaction の文字の欄）… 日本語で始めたゲームのセーブから写す（translation/sc_factions.bin）
#   ユニットの名前（52 バイト間隔、32 バイト）・基地名（304 バイト間隔、25 バイト）・地名（40 バイト間隔、32 バイト）
#   記念碑の基地名など（24 バイトの欄）
# 訳: 基地名・地名は今までの訳（基地名の一覧など）と translation/sc_names.tsv、
#     ユニットは部品（兵器・装甲・車体・特殊能力）の訳を空白でつなぐ（ゲームが名前を作るのと同じ形）
import os, re, glob, json

WORK = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(WORK)
TR = os.path.join(WORK, 'translation')

# ---- 勢力 ----
FSIZE = 1436
FFIELDS = [(52, 24), (76, 24), (100, 128), (228, 128), (356, 128), (484, 128), (740, 24), (764, 4), (768, 4),
           (772, 128), (900, 40), (940, 24), (964, 24), (988, 24), (1012, 24), (1036, 24)]

def cs(b):
    z = b.find(b'\0')
    return b[:z if z >= 0 else len(b)]

def fac_base(d):
    for m in re.finditer(rb'GAIANS\0', d):
        o = m.start() - 4
        if d[o + 28:o + 35] == b'GAIANS\0':
            return o - FSIZE
    raise SystemExit('勢力が見つからない')

def fac_records(d):
    b = fac_base(d)
    return {cs(d[b + i * FSIZE + 4:b + i * FSIZE + 28]): b + i * FSIZE for i in range(1, 8)}

# ---- 場所 ----
def units_base(d):
    o = d.find(b'Colony Pod\0')
    if o < 0: raise SystemExit('ユニットが見つからない')
    return o

BASE_SIZE = 304
def base_ok(d, o):
    x = int.from_bytes(d[o:o + 2], 'little', signed=True)
    y = int.from_bytes(d[o + 2:o + 4], 'little', signed=True)
    n = cs(d[o + 19:o + 44])
    return 0 <= x < 300 and 0 <= y < 300 and d[o + 4] < 8 and n and all(32 <= c < 127 for c in n)

def base_slots(d, ub=None):
    ub = (units_base(d) if ub is None else ub) + 52 * 512
    for m in re.finditer(rb'(?<=\0)[\x20-\x7e]{3,24}\0', d[ub:]):
        o = ub + m.start() - 19
        if base_ok(d, o): break
    else:
        return []
    while base_ok(d, o - BASE_SIZE): o -= BASE_SIZE
    res = []
    while base_ok(d, o):
        res.append(o + 19); o += BASE_SIZE
    return res

def landmark_slots(d):
    o = 0x13638
    res = []
    while True:
        s = cs(d[o:o + 32])
        if not s or not all(32 <= c < 127 for c in s): break
        res.append(o); o += 40
    return res

# ---- 訳 ----
def load_tsv(p):
    d = {}
    if os.path.exists(p):
        for l in open(p, encoding='utf-8'):
            l = l.rstrip('\r\n')
            if l and not l.startswith('#') and '\t' in l:
                a, b = l.split('\t', 1); d[a] = b
    return d

def name_dict(units, byid):
    """英語 → 日本語（項目と名前の訳から。短いものだけ）"""
    d = {}
    for u in units:
        t = byid.get(u['id'])
        if t is None or len(u['en']) > 40: continue
        if u['kind'] == 'item' or u['kind'] == 'name':
            d.setdefault(u['en'], t)
    d.update(load_tsv(os.path.join(TR, 'sc_names.tsv')))
    return d

def part_dict():
    """ユニットの名前の部品。alpha.txt と labels.txt の英日の対"""
    parts = {}
    def pair(fn):
        en = open(os.path.join(ROOT, fn), 'rb').read().decode('cp1252').split('\r\n')
        ja = open(os.path.join(WORK, 'testgame', 'SMACJP', 'txt', fn), 'rb').read().decode('euc_jp').split('\r\n')
        assert len(en) == len(ja), fn
        return en, ja
    en, ja = pair('alpha.txt')
    spec = {'#CHASSIS': [0, 2, 4, 6, 15, 17], '#WEAPONS': [1], '#DEFENSES': [1], '#REACTORS': [1], '#ABILITIES': [3], '#UNITS': [0]}
    sec = ''
    for a, b in zip(en, ja):
        if a.startswith('#'): sec = a.split()[0]; continue
        if sec in spec and a.strip() and not a.startswith(';'):
            fa, fb = a.split(','), b.split(',')
            for f in spec[sec]:
                if f < len(fa) and fa[f].strip() and fa[f].strip() != fb[f].strip():
                    parts.setdefault(fa[f].strip(), fb[f].strip())
    en, ja = pair('labels.txt')
    for a, b in zip(en, ja):
        if a in ('Battery', 'Artillery', 'Marines', 'Invaders', 'Recon', 'Sea', 'Mk'):
            parts[a] = b.strip()
    parts['Missile'] = 'ミサイル'
    parts.update(load_tsv(os.path.join(TR, 'sc_parts.tsv')))
    return parts

def unit_ja(en, parts, names):
    star = ''
    if en.startswith('*'): star, en = '*', en[1:]
    if en in names: return star + names[en]
    if en in parts: return star + parts[en]
    words = en.split(' ')
    out = []
    i = 0
    while i < len(words):
        for j in range(len(words), i, -1):
            k = ' '.join(words[i:j])
            if k in parts:
                out.append(parts[k]); i = j; break
            m = re.fullmatch(r'Mk(\d+)', k)
            if m:
                out.append(m.group(1) + parts.get('Mk', '型')); i = j; break
        else:
            return None
    s = star + ' '.join(out)
    if len(s.encode('euc_jp')) > 31:
        s = star + ''.join(out)
    return s

def translate_sc(d, jp_fac, names, parts, log, basenames):
    d = bytearray(d)
    miss = []
    def put(o, cap, ja, en):
        b = ja.encode('euc_jp')
        if len(b) > cap:
            raise SystemExit('長すぎる %r -> %r (%d > %d)' % (en, ja, len(b), cap))
        old = cs(bytes(d[o:o + cap + 1]))
        # 元の文字列のあとを 0 で埋めてから書く（欄の中だけ）
        d[o:o + max(len(old), len(b)) + 1] = b + b'\0' * (max(len(old), len(b)) + 1 - len(b))
    ub = units_base(bytes(d))
    bslots = base_slots(bytes(d), ub)
    lslots = landmark_slots(bytes(d))
    fb = fac_base(bytes(d))
    # 勢力
    recs = fac_records(bytes(d))
    for fn, o in recs.items():
        src = jp_fac.get(fn)
        if src is None: miss.append('faction:' + fn.decode()); continue
        for off, n in FFIELDS:
            d[o + off:o + off + n] = src[off:off + n]
    # ユニット
    for i in range(512):
        o = ub + 52 * i
        en = cs(bytes(d[o:o + 32]))
        if not en: continue
        en = en.decode('latin-1')
        ja = unit_ja(en, parts, names)
        if ja is None: miss.append('unit:' + en); continue
        put(o, 31, ja, en)
    # 基地
    done = set()
    for o in bslots:
        en = cs(bytes(d[o:o + 25])).decode('latin-1')
        if en in names: put(o, 24, names[en], en); done.add(o)
        else: miss.append('base:' + en)
    # 地名
    for o in lslots:
        en = cs(bytes(d[o:o + 32])).decode('latin-1')
        if en in names: put(o, 31, names[en], en)
        else: miss.append('landmark:' + en)
    # そのほか（記念碑など 24 バイトの欄）: 基地名と同じ名前で、前が 0 のものだけ
    for m in re.finditer(rb'(?<=\0)[\x20-\x7e]{3,23}(?=\0)', bytes(d)):
        o = m.start()
        if o in done or fb <= o < fb + 8 * FSIZE or ub <= o < ub + 52 * 512: continue
        en = m.group().decode('latin-1')
        if en in basenames and o > 0x20000:
            ja = names[en]
            if len(ja.encode('euc_jp')) > 23:
                miss.append('long(23):' + en); continue
            put(o, 23, ja, en)
            log('  その他 %06x %s -> %s' % (o, en, ja))
    return bytes(d), miss

def jp_factions():
    p = os.path.join(TR, 'sc_factions.bin')
    d = open(p, 'rb').read()
    return {cs(d[i * FSIZE + 4:i * FSIZE + 28]): d[i * FSIZE:(i + 1) * FSIZE] for i in range(len(d) // FSIZE)}

def scenario_scs():
    res = []
    for root, dirs, files in os.walk(os.path.join(ROOT, 'scenarios')):
        dirs.sort()
        for f in sorted(files):
            if f.lower().endswith('.sc'):
                res.append(os.path.relpath(os.path.join(root, f), ROOT))
    return res

# ---- マップのファイル（maps/*.MP）の地名 ----
def map_landmark_slots(d):
    """見出し TERRANMAP の後ろの最初の名前から、40 バイト間隔で並ぶ地名の欄"""
    def ok(o):
        n = cs(d[o:o + 32])
        return n and len(n) >= 3 and all(32 <= c < 127 for c in n)
    m = re.search(rb"(?<=\0)[A-Z][A-Za-z' -]{2,30}\0", d[16:0x4000])
    if not m: return []
    o = 16 + m.start()
    while o - 40 >= 16 and ok(o - 40): o -= 40
    res = []
    while ok(o):
        res.append(o); o += 40
    return res

def map_files():
    p = os.path.join(ROOT, 'maps')
    return sorted(os.path.join('maps', f) for f in os.listdir(p) if f.lower().endswith('.mp')) if os.path.isdir(p) else []

def translate_map(d, names):
    d = bytearray(d)
    miss = []
    for o in map_landmark_slots(bytes(d)):
        en = cs(bytes(d[o:o + 32])).decode('latin-1')
        if en not in names: miss.append('maplandmark:' + en); continue
        b = names[en].encode('euc_jp')
        if len(b) > 31: miss.append('long(31):' + en); continue
        old = cs(bytes(d[o:o + 32]))
        k = max(len(old), len(b)) + 1
        d[o:o + k] = b + b'\0' * (k - len(b))
    return bytes(d), miss

def build_all(units, byid, log=print):
    names = name_dict(units, byid)
    parts = part_dict()
    jf = jp_factions()
    # 基地名（勢力ファイルの一覧と、シナリオの基地の欄にあるもの）
    basenames = set(u['en'] for u in units if u['kind'] == 'item' and any('BASES' in c for c in u['ctx']))
    for rel in scenario_scs():
        raw = open(os.path.join(ROOT, rel), 'rb').read()
        for o in base_slots(raw):
            basenames.add(cs(raw[o:o + 25]).decode('latin-1'))
    basenames = set(b for b in basenames if b in names)
    out = {}
    allmiss = set()
    for rel in scenario_scs():
        raw = open(os.path.join(ROOT, rel), 'rb').read()
        new, miss = translate_sc(raw, jf, names, parts, log, basenames)
        assert len(new) == len(raw)
        out[rel] = (raw, new)
        allmiss.update(miss)
    for rel in map_files():
        raw = open(os.path.join(ROOT, rel), 'rb').read()
        new, miss = translate_map(raw, names)
        assert len(new) == len(raw)
        out[rel] = (raw, new)
        allmiss.update(miss)
    return out, sorted(allmiss)

if __name__ == '__main__':
    import sys
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    src = open(os.path.join(WORK, 'tools', 'build.py'), encoding='utf-8').read().split('\nif __name__')[0]
    g = {}
    exec(src, g)
    units, names, byid = g['load_translations']()
    out, miss = build_all(units, byid, log=lambda s: None)
    print('files', len(out), 'changed bytes', sum(sum(1 for a, b in zip(r, n) if a != b) for r, n in out.values()))
    print('miss', len(miss))
    for m in miss: print(' ', m)
