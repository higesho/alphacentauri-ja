# 試験用のゲーム一式（ハードリンク）を jp_work/testgame に作る。ddraw.dll（DDrawCompat）は外す。ini は写し
import os, shutil, sys
GAME = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # ゲームのフォルダ（jp_work/tools の 2 つ上）
T = os.path.join(GAME, 'jp_work', 'testgame')
SKIP_TOP = {'jp_work', 'SMACJP', 'ddraw.dll', 'winmm.dll'}
n = 0
for root, dirs, files in os.walk(GAME):
    rel = os.path.relpath(root, GAME)
    if rel == '.':
        dirs[:] = [d for d in dirs if d not in SKIP_TOP]
    dst = os.path.join(T, rel) if rel != '.' else T
    os.makedirs(dst, exist_ok=True)
    for f in files:
        if rel == '.' and f in SKIP_TOP:
            continue
        s = os.path.join(root, f); d = os.path.join(dst, f)
        if os.path.exists(d):
            continue
        if f.lower().endswith('.ini'):
            shutil.copy2(s, d)
        else:
            os.link(s, d)
        n += 1
print('linked', n)
