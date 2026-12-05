# 訳の検査: python tools/check_ja.py b001 [b002 ...]   （all で全部）
# translation/batches/bNNN.json と translation/ja/bNNN.tsv（id<TAB>訳）を突き合わせる
import json, os, re, sys, glob, collections

WORK = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TR = os.path.join(WORK, 'translation')

VAR = re.compile(r'\$[A-Z][A-Za-z_]*\d*')
SEL = re.compile(r'\$<([^<>]*)>')

def has_jp(s):
    return any(ord(c) >= 0x3040 for c in s)

def check_one(it, ja):
    err = []
    en = it['en']
    if '\t' in ja or '\n' in ja or '\r' in ja:
        err.append('タブ・改行が入っている')
    try:
        b = ja.encode('euc_jp')
    except UnicodeEncodeError as e:
        err.append('EUC-JP にできない字 %r' % ja[e.start:e.end])
        b = ja.encode('euc_jp', errors='replace')
    if it.get('limit') and len(b) > it['limit']:
        err.append('長すぎる %d > %d バイト' % (len(b), it['limit']))
    # $<M...> はそのまま
    for m in SEL.finditer(en):
        if m.group(1).startswith('M') and m.group(0) not in ja:
            err.append('%s が消えた・変わった' % m.group(0))
    # 選択子の外も中も含めて変数の数は同じ
    ve = collections.Counter(VAR.findall(en))
    vj = collections.Counter(VAR.findall(ja))
    if ve != vj:
        miss = ve - vj
        extra = vj - ve
        if miss: err.append('変数が足りない %s' % ' '.join(sorted(miss.elements())))
        if extra: err.append('変数が余分・違う %s' % ' '.join(sorted(extra.elements())))
    # 選択子は増やさない。残すなら数字はそのまま
    se = [m.group(1).split(':')[0] for m in SEL.finditer(en)]
    sj = [m.group(1).split(':')[0] for m in SEL.finditer(ja)]
    if collections.Counter(sj) - collections.Counter(se):
        err.append('選び分け $<..> の番号が英語にない %s' % sj)
    for m in SEL.finditer(ja):
        if not m.group(1).startswith('M') and ':' not in m.group(1):
            err.append('選び分けの形が変 %s' % m.group(0))
    # $LINK<a=b> の b
    le = re.findall(r'\$LINK<[^=>]*=([^>]*)>', en)
    lj = re.findall(r'\$LINK<[^=>]*=([^>]*)>', ja)
    if sorted(le) != sorted(lj):
        err.append('$LINK<…=番号> の番号部分が違う 英%s 訳%s' % (le, lj))
    for c in '{}^[]':
        if en.count(c) != ja.count(c):
            err.append('「%s」の数が違う（英 %d・訳 %d）' % (c, en.count(c), ja.count(c)))
    if ('phrase' in it['ctx'] or it['ctx'].startswith('alpha')) and ',' in ja:
        err.append('この欄は「,」を使えない（「、」にする）')
    letters = re.sub(r'\$LINK<[^>]*>|\$<[^>]*>|\$[A-Z_]+\d*|\{[^}]*\}', '', en)
    if re.search(r'[A-Za-z]{3,}', letters) and not has_jp(ja):
        err.append('訳されていない？')
    if '「「' in ja or '」」' in ja:
        err.append('かぎ括弧が二重')
    if ja.startswith('「') and ja.endswith('」') and not en.lstrip().startswith(('"', "'")):
        err.append('英語は引用符なしなのに全体を「」で囲んでいる')
    if re.match(r'\s*[#;]', ja):
        err.append('行頭に # や ; は置けない')
    return err

def check(name):
    bj = json.load(open(os.path.join(TR, 'batches', name + '.json'), encoding='utf-8'))
    p = os.path.join(TR, 'ja', name + '.tsv')
    if not os.path.exists(p):
        print(name, '訳のファイルがない', p); return 1
    got = collections.OrderedDict()
    bad = 0
    for n, l in enumerate(open(p, encoding='utf-8'), 1):
        l = l.rstrip('\r\n')
        if not l.strip() or l.startswith('#'): continue
        if '\t' not in l:
            print('%s:%d タブがない行: %s' % (name, n, l[:60])); bad += 1; continue
        k, v = l.split('\t', 1)
        k = k.strip()
        if k in got:
            print('%s:%d 同じ id が二度: %s' % (name, n, k)); bad += 1
        got[k] = v
    ids = {it['id'] for it in bj['items']}
    for k in got:
        if k not in ids:
            print('%s: この組にない id: %s' % (name, k)); bad += 1
    for it in bj['items']:
        if it['id'] not in got:
            print('%s: 訳がない %s  %s' % (name, it['id'], it['en'][:60])); bad += 1; continue
        for e in check_one(it, got[it['id']]):
            print('%s: %s %s\n    英: %s\n    訳: %s' % (name, it['id'], e, it['en'][:300], got[it['id']][:300]))
            bad += 1
    print('%s: %d 件中 誤り %d' % (name, len(bj['items']), bad))
    return bad

if __name__ == '__main__':
    names = sys.argv[1:]
    if names == ['all']:
        names = sorted(os.path.basename(p)[:-5] for p in glob.glob(os.path.join(TR, 'batches', 'b*.json')))
    tot = sum(check(n) for n in names)
    sys.exit(1 if tot else 0)
