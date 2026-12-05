"""dist/AlphaCentauri_JP.zip を作る（build/release/winmm.dll を使う。先に build.py --patch と dll/build.bat（引数なし）を走らせる）"""
import os, zipfile, hashlib
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
os.chdir(ROOT)
README = '日本語化MOD_はじめにお読みください.txt'
FILES = [('build/release/winmm.dll', 'winmm.dll')]
zp = 'dist/AlphaCentauri_JP.zip'
dll = open(FILES[0][0], 'rb').read()
if b'SMACJP-TEST' in dll or b'SMACJP_OFF' in dll:
    raise SystemExit('build/release/winmm.dll が試験版です')
if b'SMJZ' not in dll:
    raise SystemExit('build/release/winmm.dll に訳が入っていません')
txt = open('dist_src/はじめにお読みください.txt', encoding='utf-8').read().replace('\r\n', '\n').replace('\n', '\r\n')
os.makedirs('dist', exist_ok=True)
with zipfile.ZipFile(zp, 'w', zipfile.ZIP_DEFLATED) as z:
    for src, dst in FILES:
        z.write(src, dst)
    z.writestr(README, txt.encode('utf-8'))
for src, dst in FILES:
    print(dst, os.path.getsize(src), hashlib.md5(open(src, 'rb').read()).hexdigest())
print(zp, os.path.getsize(zp), hashlib.md5(open(zp, 'rb').read()).hexdigest())
