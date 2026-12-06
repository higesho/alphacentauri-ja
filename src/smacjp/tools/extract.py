# 原作の txt を読み、訳す単位（units.json）と組み立て図（layout.json）を作る
#
# 単位の種類
#   para  … 段落。表示のとき空白でつながる行をまとめたもの（訳は自由に行へ割り直す）
#   item  … 1 行 1 件（選択肢・ラベル・見出し・メニュー）
#   name  … alpha.txt や勢力ファイルの名前の欄（ほかの欄から参照されるものもある）
import json, os, re, sys, collections

GAME = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # ゲームのフォルダ（jp_work/tools の 2 つ上）
OUT = os.path.join(GAME, 'jp_work', 'translation')

# 訳す txt（ゲームが読むもの）
GENERAL = ['Script.txt', 'xscript.txt', 'help.txt', 'helpx.txt', 'concepts.txt', 'conceptsx.txt',
           'Blurbs.txt', 'blurbsx.txt', 'Interlude.txt', 'interludea.txt', 'interludex.txt',
           'alienIscript.txt', 'alienuscript.txt', 'TECHLONGS.TXT', 'TECHSHORTS.txt', 'tutor.txt',
           'labels.txt', 'menu.txt', 'monument.txt', 'holobook.txt', 'jackal.txt', 'flavor.txt',
           'basename.txt', 'SCENARIO.txt']
ALPHA = ['alpha.txt', 'alphax.txt']
FACTIONS = ['GAIANS.TXT', 'HIVE.TXT', 'UNIV.TXT', 'MORGAN.TXT', 'SPARTANS.TXT', 'BELIEVE.TXT', 'PEACE.TXT',
            'cyborg.txt', 'pirates.txt', 'drone.txt', 'angels.txt', 'fungboy.txt', 'caretake.txt', 'usurper.txt',
            'sid.txt', 'brian.txt']
LIST_FILES = {'labels.txt', 'menu.txt', 'basename.txt', 'flavor.txt'}

def scenario_files():
    """scenarios フォルダの txt（ゲームのフォルダからの相対パス）。説明書きの Readme.txt は読まれないので除く"""
    res = []
    base = os.path.join(GAME, 'scenarios')
    for root, dirs, files in os.walk(base):
        dirs.sort()
        for f in sorted(files):
            if f.lower().endswith('.txt') and f.lower() != 'readme.txt':
                res.append(os.path.relpath(os.path.join(root, f), GAME))
    return res

def read_lines(fn):
    b = open(os.path.join(GAME, fn), 'rb').read()
    t = b.decode('cp1252', errors='replace')
    nl = '\r\n' if '\r\n' in t else '\n'
    lines = t.split(nl)
    return lines, nl

units = collections.OrderedDict()  # (kind, en) -> unit
def unit(kind, en, ctx, limit=0, cat=None):
    k = (kind, cat, en)
    u = units.get(k)
    if not u:
        u = {'id': 'u%05d' % (len(units) + 1), 'kind': kind, 'en': en, 'ctx': [], 'limit': 0}
        if cat: u['cat'] = cat
        units[k] = u
    if len(u['ctx']) < 4 and ctx not in u['ctx']:
        u['ctx'].append(ctx)
    if limit and (not u['limit'] or limit < u['limit']):
        u['limit'] = limit
    return u['id']

def has_letters(s):
    return re.search(r'[A-Za-z]', s) is not None

def is_only_tokens(s):
    # $NAME0 だけ、数字だけ、などは訳さない
    t = re.sub(r'\$<[^>]*>|\$LINK<[^>]*>|\$[A-Z]+[0-9]*', '', s)
    return not has_letters(t)

TERMINAL = tuple('.!?:;"\')')
SECTION_RE = re.compile(r'^#[A-Z0-9_]')
DIRECTIVE_RE = re.compile(r'^#([a-z]+)\b\s*(.*)$')

def split_prefix(line):
    m = re.match(r'^([ \t]*\^*[ \t]*)(.*?)([ \t]*)$', line)
    return m.group(1), m.group(2), m.group(3)

LIT_FN = None  # 訳さない行を決める関数（movlist.txt 用）

def do_general(fn, layout):
    lines, nl = read_lines(fn)
    out = []  # 行ごとの組み立て指示
    section = ''
    itemlist = False
    popup = False
    block = -1         # 節の中の文の塊の番号
    in_block = False
    para = None        # いま組み立て中の段落 {'id':..., 'lines':[...]}
    paras = []
    def close_para():
        nonlocal para
        if para:
            en = ' '.join(para['texts'])
            para['id'] = unit('para', en, '%s %s' % (fn, section))
            paras.append(para)
            out.append({'t': 'para', 'id': para['id'], 'lines': para['lines'], 'prefix': para['prefix']})
            para = None
    listfile = fn in LIST_FILES
    for i, line in enumerate(lines):
        s = line.strip()
        if not s or s.startswith(';') or s.startswith('##'):
            close_para(); in_block = False
            out.append({'t': 'lit', 'i': i}); continue
        if SECTION_RE.match(s):
            close_para(); in_block = False
            section = s.split()[0]
            itemlist = False; popup = False; block = -1
            out.append({'t': 'lit', 'i': i}); continue
        if LIT_FN and LIT_FN(section, s):
            close_para(); in_block = False
            out.append({'t': 'lit', 'i': i}); continue
        m = DIRECTIVE_RE.match(s)
        if m and s.startswith('#'):
            close_para(); in_block = False
            d, arg = m.group(1), m.group(2)
            if d in ('xs', 'caption'): popup = True
            if d == 'itemlist': itemlist = True
            if d in ('caption', 'button', 'captions') and arg and has_letters(arg) and not is_only_tokens(arg):
                pre = line[:line.index(arg)]
                out.append({'t': 'item', 'i': i, 'pre': pre, 'id': unit('item', arg.strip(), '%s %s #%s' % (fn, section, d)), 'post': ''})
            else:
                out.append({'t': 'lit', 'i': i})
            continue
        if s.startswith('#'):
            close_para(); in_block = False
            out.append({'t': 'lit', 'i': i}); continue
        # 文の行
        if not in_block:
            block += 1; in_block = True
        pre, text, post = split_prefix(line)
        if not text or not has_letters(text) or is_only_tokens(text):
            close_para()
            out.append({'t': 'lit', 'i': i}); continue
        listmode = listfile or itemlist or (popup and block >= 1) or section.split()[0] in FACTION_LIST_SECTIONS or (fn == 'basename.txt')
        if listmode:
            close_para()
            if fn == 'menu.txt' and '|' in text:
                a, b = text.split('|', 1)
                out.append({'t': 'item', 'i': i, 'pre': pre, 'id': unit('item', a, '%s %s menu' % (fn, section)), 'post': '|' + b + post})
            else:
                # 基地名は name[25]（24 バイトまで）
                lim = 24 if section.split()[0] in ('#BASES', '#WATERBASES', '#GENERIC', '#REGIONBASE') else 0
                out.append({'t': 'item', 'i': i, 'pre': pre, 'id': unit('item', text, '%s %s' % (fn, section), lim), 'post': post})
            continue
        # 段落: 前の行とつなぐか
        if para and '^' not in pre:
            prev = para['texts'][-1]
            join = len(prev) >= 45 or (text[:1].islower() and not prev.endswith(TERMINAL))
            if join:
                para['texts'].append(text); para['lines'].append(i)
                continue
        close_para()
        para = {'texts': [text], 'lines': [i], 'prefix': pre}
    close_para()
    layout[fn] = {'nl': nl, 'n': len(lines), 'ops': out}

# alpha.txt の節ごとの訳す欄（番号）と、参照の欄
ALPHA_SPEC = {
    '#TERRAIN': [0, 2, 5], '#WORLDSIZE': [0], '#TIMECONTROLS': [0], '#TECHNOLOGY': [0],
    '#CHASSIS': [0, 2, 4, 6, 15, 17], '#REACTORS': [0, 1], '#WEAPONS': [0, 1], '#DEFENSES': [0, 1],
    '#ABILITIES': [0, 3, 5], '#MORALE': [0, 1], '#DEFENSEMODES': [0, 1, 2], '#OFFENSEMODES': [0, 1, 2],
    '#UNITS': [0], '#FACILITIES': [0, 5], '#ORDERS': [0], '#COMPASS': [0], '#PLANS': [0, 1], '#TRIAD': [0],
    '#RESOURCES': [0, 1], '#ENERGY': [0, 1], '#CITIZENS': [0, 1], '#DIFF': [0], '#MANDATE': [0],
    '#MOOD': [0], '#REPUTE': [0], '#MIGHT': [0, 1], '#PROPOSALS': [0, 2], '#NATURAL': [0, 1],
}
REST_SECTIONS = {'#SOCECONOMY', '#SOCEFFIC', '#SOCSUPPORT', '#SOCTALENT', '#SOCMORALE', '#SOCPOLICE',
                 '#SOCGROWTH', '#SOCPLANET', '#SOCPROBE', '#SOCINDUSTRY', '#SOCRESEARCH'}
# 欄の種類（用語集の分類に使う）
NAME_KIND = {'#TECHNOLOGY': 'tech', '#CHASSIS': 'chassis', '#REACTORS': 'reactor', '#WEAPONS': 'weapon',
             '#DEFENSES': 'armor', '#ABILITIES': 'ability', '#UNITS': 'unit', '#FACILITIES': 'facility',
             '#TERRAIN': 'terraform', '#ORDERS': 'order', '#MORALE': 'morale', '#CITIZENS': 'citizen'}

def split_fields(line):
    """値と、その前後の空白を保ったまま欄に分ける。; 以降は注釈"""
    # ; は注釈とは限らない（"Diplomatic Victory; Game Ends"）。訳す節には注釈がないので切らない
    body, comment = line, ''
    parts = body.split(',')
    return parts, comment

def join_fields(parts, comment):
    return ','.join(parts) + comment

def field_text(p):
    m = re.match(r'^(\s*)(.*?)(\s*)$', p)
    return m.group(1), m.group(2), m.group(3)

def do_alpha(fn, layout):
    lines, nl = read_lines(fn)
    out = []
    section = ''
    nline = 0
    for i, line in enumerate(lines):
        s = line.strip()
        if not s or s.startswith(';') or s.startswith('#'):
            if SECTION_RE.match(s):
                section = s.split()[0]; nline = 0
            out.append({'t': 'lit', 'i': i}); continue
        nline += 1
        spec = ALPHA_SPEC.get(section)
        fields = []
        if section == '#SOCIO':
            parts, comment = split_fields(line)
            if nline == 2 or nline == 3:
                fields = list(range(len(parts)))
            elif nline >= 4:
                fields = [0]
        elif section in REST_SECTIONS:
            k = line.find(',')
            rest = line[k + 1:] if k >= 0 else ''
            pre, txt, post = field_text(rest)
            if txt and has_letters(txt):
                out.append({'t': 'rest', 'i': i, 'head': line[:k + 1] + pre, 'id': unit('item', txt, '%s %s' % (fn, section)), 'post': post})
            else:
                out.append({'t': 'lit', 'i': i})
            continue
        elif spec is not None:
            fields = spec
        if not fields:
            out.append({'t': 'lit', 'i': i}); continue
        parts, comment = split_fields(line)
        if section == '#WORLDSIZE' and nline == 1:
            out.append({'t': 'lit', 'i': i}); continue
        if section == '#UNITS' and nline == 1:
            out.append({'t': 'lit', 'i': i}); continue
        ops = []
        for f in fields:
            if f >= len(parts): continue
            pre, txt, post = field_text(parts[f])
            star = ''
            if txt.startswith('*'):
                star, txt = '*', txt[1:]
            if not txt or not has_letters(txt) or txt in ('None', 'Disable', 'nil'):
                continue
            kind = NAME_KIND.get(section, 'misc')
            if section == '#SOCIO':
                kind = ['', '', 'soceffect', 'soccat'][nline] if nline <= 3 else 'socmodel'
            ctx = '%s %s f%d' % (fn, section, f)
            ops.append([f, unit('name', txt, ctx, cat=kind), star])
        ref = None
        if section == '#UNITS':
            ref = {'1': 'chassis0', '2': 'weapon1', '3': 'armor1'}
        out.append({'t': 'fields', 'i': i, 'ops': ops, 'ref': ref, 'sec': section})
    layout[fn] = {'nl': nl, 'n': len(lines), 'ops': out}

# 勢力ファイル: 最初の節の 1〜8 行目と言い回しの行
FACTION_LINE = {1: [(0, 40), (1, 24), (2, 24), (5, 24)], 5: [(0, 128), (1, 128)], 6: [(0, 24), (1, 24), (2, 24)],
                7: [(0, 24), (1, 128), (2, 128), (3, 128), (4, 128)], 8: [(0, 24)]}

def do_faction(fn, layout):
    lines, nl = read_lines(fn)
    out = []
    section = ''
    nsec = 0
    nline = 0
    gen_lines = []  # 一般の扱いに回す行の範囲
    i = 0
    # 1 つ目の節（勢力の定義）を手で、残りは一般の処理
    first_end = None
    for i, line in enumerate(lines):
        s = line.strip()
        if SECTION_RE.match(s):
            nsec += 1
            if nsec == 2:
                first_end = i; break
            section = s.split()[0]; nline = 0
            out.append({'t': 'lit', 'i': i}); continue
        if nsec == 0 or not s or s.startswith(';'):
            out.append({'t': 'lit', 'i': i}); continue
        nline += 1
        parts, comment = split_fields(line)
        ops = []
        if nline in FACTION_LINE:
            for f, lim in FACTION_LINE[nline]:
                if f >= len(parts): continue
                pre, txt, post = field_text(parts[f])
                if not txt or not has_letters(txt): continue
                ops.append([f, unit('name', txt, '%s L%d f%d' % (fn, nline, f), lim - 1, cat='faction'), ''])
            out.append({'t': 'fields', 'i': i, 'ops': ops, 'ref': None, 'sec': 'FACTION'})
        elif nline in (3, 4):
            out.append({'t': 'fields', 'i': i, 'ops': [], 'ref': {'0': 'soccat', '1': 'socmodel'}, 'sec': 'FACTION'})
        elif nline >= 9 and not re.match(r'^\s*[MFNmfn][12]\s*$', parts[-1] if len(parts) > 1 else 'x'):
            # 性・数の印のない句は行全体（「,」も文の一部）
            m = re.match(r'^(\s*)(.*?)(\s*)$', line)
            if m.group(2) and has_letters(m.group(2)):
                out.append({'t': 'item', 'i': i, 'id': unit('item', m.group(2), '%s L%d phrase' % (fn, nline)), 'pre': m.group(1), 'post': m.group(3)})
            else:
                out.append({'t': 'lit', 'i': i})
        elif nline >= 9:
            pre, txt, post = field_text(parts[0])
            if txt and has_letters(txt):
                ops.append([0, unit('item', txt, '%s L%d phrase' % (fn, nline)), ''])
                out.append({'t': 'fields', 'i': i, 'ops': ops, 'ref': None, 'sec': 'PHRASE'})
            else:
                out.append({'t': 'lit', 'i': i})
        else:
            out.append({'t': 'lit', 'i': i})
    # 残りを一般の処理にかけるため、一時的な名前で扱う
    rest_layout = {}
    do_general_lines(fn, lines[first_end:], first_end, rest_layout)
    out.extend(rest_layout['ops'])
    layout[fn] = {'nl': nl, 'n': len(lines), 'ops': out}

def do_general_lines(fn, lines, offset, layout):
    # do_general と同じ処理を、行の一部に対して（行番号は offset を足す）
    tmp_name = '__tmp__'
    global read_lines
    real = read_lines
    def fake(_):
        return lines, '\r\n'
    read_lines = fake
    try:
        do_general(fn, layout)
    finally:
        read_lines = real
    for op in layout[fn]['ops']:
        if 'i' in op: op['i'] += offset
        if 'lines' in op: op['lines'] = [x + offset for x in op['lines']]
    layout['ops'] = layout[fn]['ops']

# 段落のときの 'BASES' のような一覧の節は一般の処理で item になるよう、勢力ファイルを LIST 扱いにする節
FACTION_LIST_SECTIONS = {'#BASES', '#WATERBASES'}

def do_movlist(fn, layout):
    """字幕の文（^ の行と続きの行）だけ訳す。#PROJECTS の一覧・フォントや位置の数字の行はそのまま"""
    global LIT_FN
    def lit(section, s):
        return section == '#PROJECTS' or (not s.startswith('^') and
            (re.match(r'^[A-Za-z ]+,\s*\d', s) is not None or re.match(r'^[\d ,\-]+$', s) is not None))
    LIT_FN = lit
    try:
        do_general(fn, layout)
    finally:
        LIT_FN = None

# 制作スタッフで訳さない大文字の行（会社名など）
CREDITS_KEEP = {'ORIGIN SYSTEMS, INC.', 'ELECTRONIC ARTS, INC.', 'ABSOLUTE QUALITY, INC.', '"THE DANCING BABY"'}
# 制作スタッフで訳す小文字まじりの行（文）
CREDITS_SENT = {'Members of FIRAXIS Games', 'is used with the permission', 'of Kinetix, a division of',
                'Dedicated to the men and women of NASA,', "and all the world's space programs.",
                'Eternity lies ahead of us, and behind.', 'Have you drunk your fill?',
                'Lady Deirdre Skye,', '"Conversations with Planet",', 'Epilogue'}

def do_credits(fn, layout):
    """役職などの見出しと文だけ 1 行ずつ訳す。人の名前・会社名はそのまま"""
    lines, nl = read_lines(fn)
    out = []
    for i, line in enumerate(lines):
        t = line.strip()
        ok = t and not t.startswith(';') and not t.startswith('#') and has_letters(t) and t not in CREDITS_KEEP and             (not re.search(r'[a-z]', t) or t in CREDITS_SENT)
        if ok:
            pre = line[:line.index(t)]
            out.append({'t': 'item', 'i': i, 'pre': pre, 'id': unit('item', t, '%s credits' % fn, 0, 'credits'), 'post': line[line.index(t) + len(t):]})
        else:
            out.append({'t': 'lit', 'i': i})
    layout[fn] = {'nl': nl, 'n': len(lines), 'ops': out}

def main():
    layout = {}
    for fn in GENERAL:
        do_general(fn, layout)
    for fn in ALPHA:
        do_alpha(fn, layout)
    for fn in FACTIONS:
        do_faction(fn, layout)
    # シナリオ（あとから足したので最後。番号がずれないように）
    for fn in scenario_files():
        if os.path.basename(fn).lower() == 'alpha.txt':
            do_alpha(fn, layout)
        else:
            do_general(fn, layout)
    # ムービーの字幕（秘密プロジェクトの完成）と制作スタッフ（さらにあとから足した）
    do_movlist('movlist.txt', layout)
    do_credits('credits.txt', layout)
    os.makedirs(OUT, exist_ok=True)
    us = list(units.values())
    json.dump(us, open(os.path.join(OUT, 'units.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
    json.dump(layout, open(os.path.join(OUT, 'layout.json'), 'w', encoding='utf-8'), ensure_ascii=False)
    c = collections.Counter(u['kind'] for u in us)
    w = collections.Counter()
    for u in us: w[u['kind']] += len(u['en'].split())
    print('units', len(us), dict(c), 'words', dict(w))

if __name__ == '__main__':
    main()
