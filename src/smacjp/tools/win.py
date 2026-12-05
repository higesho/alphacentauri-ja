# SMAC/SMAX の試験: 起動したプロセス番号と固有のタイトル「SMACJP-TEST <pid>」で窓を特定して撮影・操作する
# （前面の窓は見ない。試験版 DLL が窓表示にする）
import ctypes, ctypes.wintypes as W, json, os, subprocess, sys, time, shutil
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # ゲームのフォルダ（jp_work/tools の 2 つ上）
WORK = os.path.join(ROOT, 'jp_work')
GAME = os.path.join(WORK, 'testgame')  # ハードリンクの試験用一式（mk_testgame.py）
STATE = os.path.join(WORK, 'test', 'win.json')
SHOTS = os.path.join(WORK, 'shots')
INI = os.path.join(GAME, 'Alpha Centauri.Ini')
CMD = os.path.join(GAME, 'SMACJP', 'cmd.txt')
u = ctypes.windll.user32
g = ctypes.windll.gdi32
u.SetProcessDPIAware()

def save_state(d):
    os.makedirs(os.path.dirname(STATE), exist_ok=True)
    json.dump(d, open(STATE, 'w'))
def load_state():
    return json.load(open(STATE))

def windows_of(pid):
    res = []
    @ctypes.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
    def cb(h, l):
        p = W.DWORD()
        u.GetWindowThreadProcessId(h, ctypes.byref(p))
        if p.value == pid:
            t = ctypes.create_unicode_buffer(256); u.GetWindowTextW(h, t, 256)
            r = W.RECT(); u.GetClientRect(h, ctypes.byref(r))
            res.append((h, t.value, r.right, r.bottom, bool(u.IsWindowVisible(h))))
        return True
    u.EnumWindows(cb, 0)
    return res

def hwnd():
    st = load_state()
    want = 'SMACJP-TEST %d' % st['pid']
    for w in windows_of(st['pid']):
        if w[1] == want:
            return w[0]
    raise SystemExit('window "%s" not found' % want)

def shot(name='shot', scale=1.0):
    h = hwnd()
    r = W.RECT(); u.GetClientRect(h, ctypes.byref(r))
    w, hh = r.right, r.bottom
    hdc = u.GetDC(h)
    mdc = g.CreateCompatibleDC(hdc)
    bmp = g.CreateCompatibleBitmap(hdc, w, hh)
    g.SelectObject(mdc, bmp)
    u.PrintWindow(h, mdc, 3)
    class BMI(ctypes.Structure):
        _fields_ = [('biSize', W.DWORD), ('biWidth', W.LONG), ('biHeight', W.LONG), ('biPlanes', W.WORD),
                    ('biBitCount', W.WORD), ('biCompression', W.DWORD), ('biSizeImage', W.DWORD),
                    ('biXPelsPerMeter', W.LONG), ('biYPelsPerMeter', W.LONG), ('biClrUsed', W.DWORD),
                    ('biClrImportant', W.DWORD)]
    bmi = BMI(); bmi.biSize = ctypes.sizeof(BMI); bmi.biWidth = w; bmi.biHeight = -hh
    bmi.biPlanes = 1; bmi.biBitCount = 32
    buf = ctypes.create_string_buffer(w * hh * 4)
    g.GetDIBits(mdc, bmp, 0, hh, buf, ctypes.byref(bmi), 0)
    g.DeleteObject(bmp); g.DeleteDC(mdc); u.ReleaseDC(h, hdc)
    img = Image.frombuffer('RGB', (w, hh), buf, 'raw', 'BGRX', 0, 1)
    if scale != 1.0:
        img = img.resize((int(w * scale), int(hh * scale)))
    os.makedirs(SHOTS, exist_ok=True)
    p = os.path.join(SHOTS, name + '.png')
    img.save(p)
    print(p, w, hh)

def send(lines):
    t = time.time()
    while os.path.exists(CMD) and time.time() - t < 10:
        time.sleep(0.05)
    open(CMD, 'w').write('\n'.join(lines) + '\n')
    t = time.time()
    while os.path.exists(CMD) and time.time() - t < 10:
        time.sleep(0.05)

def set_ini_dd(v):
    s = open(INI, 'rb').read().decode('latin-1')
    s2 = s.replace('DirectDraw=%d' % (1 - v), 'DirectDraw=%d' % v)
    if s2 != s:
        open(INI, 'wb').write(s2.encode('latin-1'))

VK = {'enter': 0x0D, 'esc': 0x1B, 'space': 0x20, 'up': 0x26, 'down': 0x28, 'left': 0x25, 'right': 0x27,
      'tab': 0x09, 'back': 0x08, 'f1': 0x70, 'f2': 0x71, 'f3': 0x72, 'f4': 0x73, 'f5': 0x74, 'f6': 0x75,
      'f7': 0x76, 'f8': 0x77, 'f9': 0x78, 'f10': 0x79, 'f11': 0x7A, 'f12': 0x7B, 'home': 0x24, 'end': 0x23,
      'pgup': 0x21, 'pgdn': 0x22, 'plus': 0x6B, 'minus': 0x6D, 'shift': 0x10, 'ctrl': 0x11}

def start(exe='terranx.exe'):
    # 試験の間は DirectDraw=0（GDI で窓に描く）。元の ini は test/ に控え、kill で戻す
    shutil.copy2(os.path.join(WORK, 'build', 'test', 'winmm.dll'), os.path.join(GAME, 'winmm.dll'))
    set_ini_dd(0)
    if os.path.exists(CMD):
        os.remove(CMD)
    env = dict(os.environ, __COMPAT_LAYER='RunAsInvoker')
    p = subprocess.Popen([os.path.join(GAME, exe)], cwd=GAME, env=env)
    save_state({'pid': p.pid, 'exe': exe})
    print('pid', p.pid)

def kill():
    st = load_state()
    os.system('taskkill /F /PID %d' % st['pid'])

if __name__ == '__main__':
    c = sys.argv[1]
    a = sys.argv[2:]
    if c == 'start': start(a[0] if a else 'terranx.exe')
    elif c == 'list': print(windows_of(load_state()['pid']))
    elif c == 'shot': shot(a[0] if a else 'shot', float(a[1]) if len(a) > 1 else 1.0)
    elif c == 'key':
        ls = []
        for k in a:
            n = 1; mod = 0
            while len(k) > 2 and k[1] == '+' and k[0] in 'csa':  # c+k = Ctrl+K, s+ = Shift, a+ = Alt
                mod |= {'c': 1, 's': 2, 'a': 4}[k[0]]; k = k[2:]
            if '*' in k: k, n = k.split('*'); n = int(n)
            vk = VK.get(k.lower()) or ord(k.upper())
            ls.append('key %x %d %d' % (vk, n, mod))
        send(ls)
    elif c == 'click': send(['click %s %s' % (a[0], a[1])])
    elif c == 'rclick': send(['click %s %s r' % (a[0], a[1])])
    elif c == 'dclick': send(['dclick %s %s' % (a[0], a[1])])
    elif c == 'mouse': send(['mouse %s %s' % (a[0], a[1])])
    elif c == 'char': send(['char ' + ' '.join(a)])
    elif c == 'kill': kill()
