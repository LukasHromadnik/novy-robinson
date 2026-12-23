"""Makes menu/, the high-resolution menu: enlarge.py <folder with shots from menu_shots.sh> <4x-FSDedither-Riven.pth> <output folder>
Needs torch, spandrel, pillow. The network (openmodeldb.info, GPL-3.0) removes the dithering and enlarges 4 times."""
import sys, os, numpy as np, torch
from PIL import Image
from spandrel import ModelLoader
shots, model, out = sys.argv[1:4]; os.makedirs(out, exist_ok=True)
dev = 'mps' if torch.backends.mps.is_available() else 'cpu'; net = ModelLoader(device=dev).load_from_file(model).eval()
L = lambda n: np.array(Image.open(f'{shots}/{n}.bmp').convert('RGB'))
def big(a):
    with torch.no_grad(): x = net(torch.from_numpy(a.copy()).float().permute(2, 0, 1)[None].to(dev) / 255).clamp(0, 1)
    return (x[0].permute(1, 2, 0).cpu().numpy() * 255 + .5).astype('uint8')
main, moved = L('main'), L('knobs')
# the round knob: where it is in "main" and nowhere near in "knobs"
K = []; base = main.copy()
for y0, y1 in ((290, 328), (350, 388), (412, 450)):
    d = (main != moved).any(2); d[:y0] = d[y1:] = False; xs = np.nonzero(d.any(0))[0]; gap = np.nonzero(np.diff(xs) > 8)[0]; assert len(gap) == 1, xs
    parts = [(xs[0], xs[gap[0]]), (xs[gap[0] + 1], xs[-1])]; ys = np.nonzero(d.any(1))[0]; flat = [(main[ys[0]:ys[-1] + 1, a:b + 1] == (189, 148, 0)).all(2).sum() for a, b in parts]; a, b = parts[int(np.argmax(flat))]
    m = d[ys[0]:ys[-1] + 1, a:b + 1]; K.append((a, ys[0], main[ys[0]:ys[-1] + 1, a:b + 1].copy(), m)); base[ys[0]:ys[-1] + 1, a:b + 1] = moved[ys[0]:ys[-1] + 1, a:b + 1]
    print('knob', a, ys[0], m.shape, m.sum())
def merge(page, names):
    p = page.copy()
    for n in names: s = L(n); d = (s != page).any(2); p[d] = s[d]
    return p
load, save = L('load'), L('save')
# neighbouring buttons on separate pages: a tile can touch two, and only one is pressed at a time
P = [base, merge(main, ['press1', 'press3', 'press5']), merge(main, ['press2', 'press4']), load, merge(load, ['loadpress1', 'loadpress2']), save, merge(save, ['savepress1', 'savepress2'])]
lit = save.copy()
for i in range(5, 12): r = np.s_[50 + i // 4 * 130:146 + i // 4 * 130, 16 + i % 4 * 160:144 + i % 4 * 160]; lit[r] = L(f'lit{i}')[r]
P.append(lit)
P[1][285:460] = P[2][285:460] = base[285:460]
bgrx = lambda a: np.dstack([a[..., 2], a[..., 1], a[..., 0], np.zeros(a.shape[:2], 'uint8')]).tobytes()
open(f'{out}/pages.bin', 'wb').write(b''.join(map(bgrx, P)))
for i, a in enumerate(P): Image.fromarray(big(a)).save(f'{out}/page{i}.jpg', quality=95, subsampling=0)
a, y, px, m = K[0]; h, w = m.shape; assert all(k[3].shape == (h, w) for k in K), [k[3].shape for k in K]
m = K[0][3] | K[1][3] | K[2][3]; assert all((k[2][m] == px[m]).all() for k in K)
b = big(main)[y * 4:(y + h) * 4, a * 4:(a + w) * 4].astype(float); Y, X = np.mgrid[0:h * 4, 0:w * 4] + .5
al = np.clip((1 - np.hypot((X - w * 2) / (w * 2), (Y - h * 2) / (h * 2))) * w * 2 + .5, 0, 1); pm = lambda c, a_: np.dstack([c[..., 2] * a_, c[..., 1] * a_, c[..., 0] * a_, 255 * a_]).round().astype('uint8').tobytes()
open(f'{out}/knob.bin', 'wb').write(np.array([w, h, K[0][1], K[1][1], K[2][1]], '<i4').tobytes() + pm(px, m.astype(float)) + pm(b, al))
