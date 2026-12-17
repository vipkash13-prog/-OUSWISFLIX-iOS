#!/usr/bin/env python3
# The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user.
# Usage: tools/ios/make-icons.py <out dir>
# Draws the app's mark as tools/phone/make-icons.py does (the purple field lit from the top, the white rounded play
# sign) for iOS: the icon fills its whole square (iOS rounds the corners itself, an icon may not be see-through), the
# launch mark is the start screen's disc on nothing, and the launch pictures of iOS 12 and 13 are the plain dark page.
import zlib, struct, sys, math, os, subprocess, shutil
HERE = os.path.dirname(os.path.abspath(__file__))
def png(path, W, H, px, alpha=True):
    bpp = 4 if alpha else 3; raw = b''.join(b'\x00' + bytes(px[y*W*bpp:(y+1)*W*bpp]) for y in range(H))
    def ch(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', W, H, 8, 6 if alpha else 2, 0, 0, 0)) + ch(b'IDAT', zlib.compress(raw, 9)) + ch(b'IEND', b''))
def tri_d(x, y):
    A = (0.43, 0.31); B = (0.43, 0.69); C = (0.74, 0.50)
    def seg(p, q):
        ex, ey = q[0]-p[0], q[1]-p[1]; t = max(0, min(1, ((x-p[0])*ex + (y-p[1])*ey) / (ex*ex+ey*ey))); return math.hypot(x-p[0]-t*ex, y-p[1]-t*ey)
    def side(p, q):
        ex, ey = q[0]-p[0], q[1]-p[1]; return (x-p[0])*ey - (y-p[1])*ex
    d = min(seg(A, B), seg(B, C), seg(C, A)); inside = side(A, B) <= 0 and side(B, C) <= 0 and side(C, A) <= 0 or side(A, B) >= 0 and side(B, C) >= 0 and side(C, A) >= 0
    return -d if inside else d
def draw(W, discR, path, triR, square):
    S = 3; bpp = 3 if square else 4; px = bytearray(W*W*bpp)
    for j in range(W):
        for i in range(W):
            r = g = b = a = 0.0
            for sj in range(S):
                for si in range(S):
                    x = (i + (si+.5)/S) / W; y = (j + (sj+.5)/S) / W; d = math.hypot(x-.5, y-.5)
                    if not square and d > discR: continue
                    t = (y-.5) / (2*min(discR, .36)) + .5; t = max(0, min(1, t))
                    cr, cg, cb = 0x6a + (0x2f-0x6a)*t, 0x45 + (0x1a-0x45)*t, 0xe0 + (0x9e-0xe0)*t; li = 26 * max(0, 1 - t) / 255.0; cr, cg, cb = cr + (255-cr)*li, cg + (255-cg)*li, cb + (255-cb)*li
                    u, v = (x-.5)/triR*.5+.5, (y-.5)/triR*.5+.5
                    if tri_d(u, v) < 0.045: cr, cg, cb = 255, 255, 255
                    r += cr; g += cg; b += cb; a += 1
            n = S*S
            if a: px[(j*W+i)*bpp:(j*W+i)*bpp+bpp] = bytes((int(r/a), int(g/a), int(b/a), int(255*a/n))[:bpp])
    png(path, W, W, px, alpha=not square)
out = sys.argv[1]; os.makedirs(out, exist_ok=True)
def sips(src, dst, w, h=None): subprocess.check_call(['sips', '-z', str(h or w), str(w), src, '--out', dst], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
# the icon: drawn once at 512, the sizes iOS asks for made from it
master = f'{out}/icon_master.png'; shutil.copyfile(os.path.join(HERE, 'ouswisflix-icon.png'), master)   # OUSWISFLIX: its own icon (512, opaque), not the drawn purple mark
for name, pts, scales in [('AppIcon20x20', 20, (2, 3)), ('AppIcon29x29', 29, (2, 3)), ('AppIcon40x40', 40, (2, 3)), ('AppIcon60x60', 60, (2, 3))]:
    for s in scales: sips(master, f'{out}/{name}@{s}x.png', pts * s)
for name, pts, scales in [('AppIcon20x20', 20, (1, 2)), ('AppIcon29x29', 29, (1, 2)), ('AppIcon40x40', 40, (1, 2)), ('AppIcon76x76', 76, (1, 2)), ('AppIcon83.5x83.5', 83.5, (2,))]:
    for s in scales: sips(master, f'{out}/{name}{"@%dx" % s if s > 1 else ""}~ipad.png', int(pts * s))
os.remove(master)
# the launch mark (iOS 14 on) and the start cover's mark: the start screen's disc, 47 % of a 287-point square
shutil.copyfile(os.path.join(HERE, 'ouswisflix-launch.png'), f'{out}/LaunchMark@2x.png');   # OUSWISFLIX: its own mark, 47 % of the square
 sips(f'{out}/LaunchMark@2x.png', f'{out}/LaunchMark@3x.png', 861); sips(f'{out}/LaunchMark@2x.png', f'{out}/splash_mark.png', 574)
# iOS 12 and 13: a picture per screen size, the plain page (#0C0B11); without them the app is shown small, in a frame
SIZES = [(320, 568, 2), (375, 667, 2), (414, 736, 3), (375, 812, 3), (414, 896, 2), (414, 896, 3), (768, 1024, 2), (810, 1080, 2), (834, 1112, 2), (834, 1194, 2), (1024, 1366, 2)]
plist = []
for w, h, s in SIZES:
    for land in (0, 1):
        if land and w < 414: continue  # (small phones start upright)
        W, H = (h, w) if land else (w, h); name = 'Default-%dx%d%s' % (w, h, '-Landscape' if land else '')
        f = f'{out}/{name}@{s}x.png'
        if not os.path.exists(f): png(f, W * s, H * s, bytes((0x0C, 0x0B, 0x11)) * (W * s * H * s), alpha=False)
        e = '<dict><key>UILaunchImageMinimumOSVersion</key><string>8.0</string><key>UILaunchImageName</key><string>%s</string><key>UILaunchImageOrientation</key><string>%s</string><key>UILaunchImageSize</key><string>{%d, %d}</string></dict>' % (name, 'Landscape' if land else 'Portrait', w, h)
        if e not in plist: plist.append(e)
open(f'{out}/launchimages.plistpart', 'w').write(''.join(plist))
print('icons and launch pictures in', out)
