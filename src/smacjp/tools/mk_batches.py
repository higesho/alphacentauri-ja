# 訳す文（name 以外）をファイル順に組に分ける → translation/batches/bNNN.json
# 各組には、その組の英文に出てくる用語集の語（英→日）を添える
import json, os, re, sys

WORK = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TR = os.path.join(WORK, 'translation')
OUT = os.path.join(TR, 'batches')
WORDS = int(sys.argv[1]) if len(sys.argv) > 1 else 1800

def load_names():
    d = {}
    for l in open(os.path.join(TR, 'glossary_names.tsv'), encoding='utf-8'):
        l = l.rstrip('\r\n')
        if not l or l.startswith('#') or '\t' not in l: continue
        a, b = l.split('\t', 1)
        if ':' in a.split(' ')[0] and re.match(r'^[a-z]+:', a): a = a.split(':', 1)[1]
        if len(a) < 3 or ';' in a: continue
        d.setdefault(a, b)
    return d

def main():
    units = json.load(open(os.path.join(TR, 'units.json'), encoding='utf-8'))
    names = load_names()
    # 長い語から先に（部分一致の取りこぼしを減らす）
    keys = sorted(names, key=len, reverse=True)
    pats = [(k, re.compile(r'(?<![A-Za-z])' + re.escape(k) + r'(?![A-Za-z])')) for k in keys]
    todo = [u for u in units if u['kind'] != 'name']
    batches = []
    cur, cw, cfile = [], 0, None
    for u in todo:
        f = u['ctx'][0].split()[0]
        w = len(u['en'].split())
        # 大きいファイルの境目では組を切る（小さいファイルはまとめる）
        if cur and (cw + w > WORDS or (f != cfile and cw > WORDS * 0.6)):
            batches.append(cur); cur, cw = [], 0
        cur.append(u); cw += w; cfile = f
    if cur:
        if batches and sum(len(u['en'].split()) for u in cur) < 300: batches[-1].extend(cur)
        else: batches.append(cur)
    os.makedirs(OUT, exist_ok=True)
    for i, b in enumerate(batches, 1):
        text = '\n'.join(u['en'] for u in b)
        terms = {}
        for k, p in pats:
            if p.search(text):
                terms[k] = names[k]
                text = p.sub(' ', text)
        items = []
        for u in b:
            it = {'id': u['id'], 'kind': u['kind'], 'ctx': u['ctx'][0], 'en': u['en']}
            if u.get('limit'): it['limit'] = u['limit']
            items.append(it)
        name = 'b%03d' % i
        json.dump({'batch': name, 'items': items, 'terms': terms},
                  open(os.path.join(OUT, name + '.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
    print(len(batches), 'batches', [sum(len(u['en'].split()) for u in b) for b in batches])

main()
