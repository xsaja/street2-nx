"""The Switch controller of switch/textures/, in place of the Xbox one the game shows.

Each picture of the Xbox controller in the menus is replaced whole (<hash>.png) by one of the same place and size: the
controller itself, its shadow, its glow or its brush outline. No game art goes in: the outlines are drawn here around
the controller's own shape. The lines of the controls menu, which point at its buttons, are moved by game/hooks.cpp.
The controller is a picture without logos that xsaja generated with Google Flow, its background removed, 512 wide.

python -I tools/make_pads.py <controller picture> <game's data folder> <out folder>
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pngio  # noqa: E402
from make_glyphs import big, box_of, pictures, refpack, texture_hash  # noqa: E402

SS = 3  # supersampling
# movie, picture's number -> how it is drawn, the box of the controller's body in it, and output pixels per texel. The
# same picture in another movie has the same hash.
PADS = {
    ('f_GAME_i_0100', '7'): ('plain', (0.5, 0.5, 87.5, 66.5), 4),       # pick sides
    ('f_CP_i_0050', '7'): ('plain', (0.5, 0.5, 73.5, 55), 4),
    ('f_GAME_i_0100', '10'): ('shadow', (0, 1, 64, 63), 4),
    ('f_CP_i_0050', '1'): ('shadow', (35, 17, 264, 188), 1),          # the free places
    ('f_GAME_i_0100', '3'): ('outline', (10, 5, 122.5, 56), 4),         # around the chosen one
    ('f_CP_i_0050', '4'): ('glow', (9, 9, 85, 65), 2),
    ('f_OPTIONS_i_0500', '10'): ('drawn', (15, 9, 240.5, 117.5), 2),  # the controls menu
    ('f_INGAME_i_1500', '14'): ('drawn', (15, 9, 240.5, 117.5), 2),
    ('f_LOADING_i_0001', '30'): ('drawn', (30, 53, 227, 201), 2),     # the loading screens
}


class Pad:
    def __init__(self, path):
        self.w, self.h, self.px = pngio.read(path)
        self.box = box_of(self.w, self.h, [self.px[i * 4 + 3] for i in range(self.w * self.h)], 128)

    def draw(self, w, h, how, box, zoom):
        x0, y0, x1, y1 = [v * zoom for v in box]
        kx, ky = (self.box[2] - self.box[0]) / (x1 - x0), (self.box[3] - self.box[1]) / (y1 - y0)
        W, H = w * zoom, h * zoom
        cover, colour = [0.0] * (W * H), [(0, 0, 0)] * (W * H)
        for y in range(max(0, int(y0) - 1), min(H, int(y1) + 2)):
            for x in range(max(0, int(x0) - 1), min(W, int(x1) + 2)):
                acc, n = [0.0] * 3, 0.0
                for j in range(SS):
                    v = int(self.box[1] + (y + (j + .5) / SS - y0) * ky)
                    for i in range(SS):
                        u = int(self.box[0] + (x + (i + .5) / SS - x0) * kx)
                        if 0 <= u < self.w and 0 <= v < self.h:
                            o = (v * self.w + u) * 4
                            a = self.px[o + 3] / 255
                            n += a
                            for c in range(3):
                                acc[c] += self.px[o + c] * a
                if n:
                    cover[y * W + x] = n / (SS * SS)
                    colour[y * W + x] = tuple(c / n for c in acc)
        far = self.distance(cover, W, H) if how != 'plain' else None
        # the outline goes on under the controller: the two screens that use it draw it at different sizes
        inner = self.distance([1 - c for c in cover], W, H) if how == 'outline' else None
        out = bytearray(W * H * 4)
        for i in range(W * H):
            d = far[i] / zoom if far else 0
            if how == 'plain':
                layers = ((colour[i], cover[i]),)
            elif how == 'shadow':
                layers = (((0, 0, 0), 0.8 * max(cover[i], fade(d, 0, 2))),)
            elif how == 'glow':
                layers = (((255, 255, 185), max(fade(d, 1.6, 7) ** 2 * .7, fade(d, 1.2, 2.2)) * (1 - cover[i])),)
            else:  # a white brush line around it, over a soft shadow
                near, wide = (0, 5) if how == 'outline' else (3, 7.5)
                line = fade(d, wide - .5, wide + .5) * (fade(inner[i] / zoom, 8, 9) if inner else 1 - fade(d, near - .5, near + .5))
                shade = fade(d, wide - 1, wide + 4) * .6 * (1 - cover[i])
                layers = ((0, 0, 0), shade), ((240, 238, 240), line * .93), (colour[i], cover[i] if how == 'drawn' else 0)
            rgb, a = (0, 0, 0), 0.0
            for c, k in layers:
                both = k + a * (1 - k)
                if both > 0:
                    rgb = tuple((p * k + q * a * (1 - k)) / both for p, q in zip(c, rgb))
                a = both
            if a > .004:
                out[i * 4:i * 4 + 4] = bytes([*(min(255, int(c)) for c in rgb), min(255, int(a * 255))])
        return out

    @staticmethod
    def distance(cover, W, H):
        """how far each pixel is from the controller, in two passes"""
        far = [0.0 if c > .5 else 1e9 for c in cover]
        for order in (1, -1):
            for y in range(H)[::order]:
                for x in range(W)[::order]:
                    i = y * W + x
                    if far[i]:
                        for ox, oy, d in ((-1, 0, 1), (0, -1, 1), (-1, -1, 1.414), (1, -1, 1.414)):
                            X, Y = x + ox * order, y + oy * order
                            if 0 <= X < W and 0 <= Y < H and far[Y * W + X] + d < far[i]:
                                far[i] = far[Y * W + X] + d
        return far


def fade(d, a, b):
    """1 up to a, 0 from b"""
    t = min(1, max(0, (b - d) / (b - a)))
    return t * t * (3 - 2 * t)


def main():
    pad, (game, out) = Pad(sys.argv[1]), sys.argv[2:4]
    done = set()
    for archive in ('fe.viv', 'ig.viv'):
        with open(os.path.join(game, 'aptanims', archive), 'rb') as f:
            movies = dict(big(f.read()))
        for movie in dict.fromkeys(m for m, _ in PADS):
            for name, d in big(refpack(movies[movie + '.big'])) if movie + '.big' in movies else ():
                if not name.endswith('.xsh'):
                    continue
                for number, kind, w, h, px, _ in pictures(refpack(d)):
                    if (movie, number) not in PADS or kind != 97:
                        continue
                    key = texture_hash(px, b'', w, h, 0x0E)
                    if key in done:
                        continue
                    done.add(key)
                    how, box, zoom = PADS[movie, number]
                    pngio.write(os.path.join(out, f'{key:016x}.png'), w * zoom, h * zoom, pad.draw(w, h, how, box, zoom))
                    print(f'{key:016x}.png', archive, movie, number, how, f'{w}x{h}', flush=True)


if __name__ == '__main__':
    main()
