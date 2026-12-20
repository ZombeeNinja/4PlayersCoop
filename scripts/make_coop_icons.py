"""Draw the weapon wheel icons (original art) into runtime/shvi/coop_icons/*.tga.

Side-on stencils in the manner of a modern weapon wheel: flat near-white shapes with real gun
proportions, muzzle to the right, parts split by thin see-through gaps, over a soft dark shadow.
Coordinates below are on a 512 x 256 canvas; files are 256 x 128, close to the size on screen, as
the overlay has no mipmaps. It reads uncompressed 32-bit TGA only. Needs numpy and opencv-python.

    python scripts/make_coop_icons.py [out_dir] [preview.png]
"""
import sys
from pathlib import Path

import cv2
import numpy as np

W, H, SS = 512, 256, 4  # canvas, supersampling


def smooth(points, rounds=2):
    """Chaikin corner cutting: turns a coarse closed outline into a curved one."""
    p = np.array(points, np.float64)
    for _ in range(rounds):
        q = np.roll(p, -1, axis=0)
        p = np.stack([p * 0.75 + q * 0.25, p * 0.25 + q * 0.75], 1).reshape(-1, 2)
    return p


class Icon:
    def __init__(self):
        self.m = np.zeros((H * SS, W * SS), np.uint8)
        self.tone = np.full((H * SS, W * SS), 255, np.uint8)  # darker panels

    def _pts(self, pts):
        return [np.round(np.array(pts, np.float64) * SS).astype(np.int32)]

    def add(self, *pts, curve=0):
        cv2.fillPoly(self.m, self._pts(smooth(pts, curve) if curve else pts), 255, cv2.LINE_AA)

    def cut(self, *pts, curve=0):
        cv2.fillPoly(self.m, self._pts(smooth(pts, curve) if curve else pts), 0, cv2.LINE_AA)

    def box(self, x0, y0, x1, y1):
        self.add((x0, y0), (x1, y0), (x1, y1), (x0, y1))

    def gap(self, *pts, t=2.2):  # thin see-through seam between parts
        cv2.polylines(self.m, self._pts(pts), False, 0, max(1, int(t * SS)), cv2.LINE_AA)

    def bar(self, *pts, t=4.0):  # solid stroke
        cv2.polylines(self.m, self._pts(pts), False, 255, max(1, int(t * SS)), cv2.LINE_AA)

    def shade(self, level, *pts):  # a panel in a darker grey
        cv2.fillPoly(self.tone, self._pts(pts), level, cv2.LINE_AA)

    def disc(self, x, y, r, value=255):
        cv2.circle(self.m, (int(x * SS), int(y * SS)), int(r * SS), value, -1, cv2.LINE_AA)

    def guard(self, *pts, t=5.0):  # trigger guard
        cv2.polylines(self.m, self._pts(smooth_open(pts)), False, 255, int(t * SS), cv2.LINE_AA)

    def render(self):
        a = cv2.resize(self.m, (W, H), interpolation=cv2.INTER_AREA).astype(np.float32) / 255
        tone = cv2.resize(self.tone, (W, H), interpolation=cv2.INTER_AREA).astype(np.float32) / 255
        shadow = np.clip(cv2.GaussianBlur(a, (0, 0), 5.0) * 1.15, 0, 1) * 0.72
        alpha = a + shadow * (1 - a)
        light = 0.97 * tone
        grey = np.where(alpha > 0, light * a / np.maximum(alpha, 1e-4), 0)
        return np.dstack([grey, grey, grey, alpha])


def smooth_open(pts, rounds=3):
    p = np.array(pts, np.float64)
    for _ in range(rounds):
        a, b = p[:-1], p[1:]
        mid = np.stack([a * 0.75 + b * 0.25, a * 0.25 + b * 0.75], 1).reshape(-1, 2)
        p = np.vstack([p[:1], mid, p[-1:]])
    return p


def pistol():
    i = Icon()
    i.add((122, 62), (128, 56), (392, 56), (398, 62), (398, 98), (122, 98))                 # slide
    i.add((134, 50), (152, 50), (152, 57), (134, 57)); i.add((376, 48), (386, 48), (388, 57), (372, 57))  # sights
    i.add((118, 102), (390, 102), (390, 120), (300, 122), (292, 130), (214, 130), (206, 136), (186, 214),
          (184, 222), (114, 222), (110, 214), (134, 138), (132, 124), (112, 112))            # frame and grip
    i.add((106, 222), (188, 222), (186, 232), (104, 232))                                    # magazine base
    i.guard((290, 124), (290, 166), (276, 176), (222, 176), (206, 166), t=6)
    i.bar((246, 128), (250, 146), (242, 160), t=6)
    for k in range(7):
        i.gap((138 + k * 8, 64), (138 + k * 8, 94), t=2.6)
    i.gap((228, 56), (232, 78), (292, 78), (296, 56), t=2.6)                                 # ejection port
    i.gap((108, 221), (190, 221), t=2.4)
    i.shade(176, (138, 146), (194, 146), (176, 210), (122, 210))
    i.shade(205, (312, 104), (386, 104), (386, 117), (312, 117))
    return i


def smg():
    i = Icon()
    i.add((96, 78), (330, 78), (338, 84), (338, 116), (96, 116))                             # receiver
    i.add((342, 84), (412, 84), (418, 92), (418, 112), (410, 118), (342, 118))               # handguard
    i.box(420, 92, 470, 104); i.box(452, 88, 476, 108)                                       # barrel
    i.add((110, 66), (134, 66), (134, 78), (110, 78)); i.add((398, 62), (410, 62), (412, 84), (394, 84))  # sights
    i.box(146, 70, 320, 76)                                                                  # rail
    i.bar((98, 88), (28, 88), t=7); i.bar((98, 106), (44, 106), (30, 112), t=7)              # wire stock
    i.add((20, 78), (32, 78), (36, 150), (22, 150))
    i.add((136, 116), (206, 116), (202, 134), (184, 200), (136, 200), (148, 148))            # grip
    i.guard((258, 118), (258, 150), (246, 158), (206, 158), (198, 148), t=6)
    i.bar((226, 118), (230, 134), (224, 146), t=6)
    i.add((268, 120), (316, 120), (318, 160), (334, 222), (290, 230), (272, 168))            # curved magazine
    i.gap((262, 118), (326, 118), t=2.6)
    for y in (150, 168, 186, 204):
        i.gap((274 + (y - 150) * 0.18, y), (322 + (y - 150) * 0.22, y - 6), t=2)
    i.gap((214, 86), (286, 86), (286, 100), (214, 100), (214, 86), t=2.4)
    i.shade(190, (346, 90), (414, 90), (414, 114), (346, 114))
    i.shade(176, (152, 136), (196, 136), (180, 194), (142, 194))
    for k in range(5):
        i.gap((354 + k * 12, 92), (354 + k * 12, 112), t=2)
    return i


def rifle():
    i = Icon()
    i.add((14, 88), (30, 82), (104, 86), (104, 112), (74, 116), (34, 146), (16, 146))        # stock
    i.box(104, 92, 146, 108)                                                                 # buffer tube
    i.add((148, 78), (272, 78), (276, 84), (276, 122), (236, 122), (148, 120), (142, 108), (142, 88))  # receiver
    i.add((280, 82), (392, 82), (398, 88), (398, 112), (392, 116), (280, 116))               # handguard
    i.box(400, 94, 478, 104); i.add((462, 90), (500, 90), (500, 108), (462, 108))            # barrel, brake
    i.box(150, 70, 388, 76)                                                                  # top rail
    i.add((176, 46), (244, 46), (248, 52), (248, 64), (238, 70), (182, 70), (172, 64), (172, 52))  # optic
    i.add((376, 50), (386, 50), (390, 71), (370, 71))
    i.add((158, 120), (196, 120), (190, 140), (176, 190), (138, 188), (152, 146))            # grip
    i.guard((238, 122), (236, 150), (226, 158), (200, 158), (188, 150), t=5)
    i.bar((212, 122), (215, 136), (210, 146), t=5)
    i.add((240, 124), (282, 124), (286, 160), (304, 212), (264, 222), (246, 172))            # magazine
    i.gap((234, 123), (290, 123), t=2.6); i.gap((148, 99), (274, 99), t=2)
    i.gap((204, 84), (242, 84), (242, 94), t=2.4); i.gap((104, 86), (104, 114), t=2.6)
    i.cut((36, 112), (78, 106), (40, 132))
    for k in range(7):
        i.gap((292 + k * 15, 96), (301 + k * 15, 96), t=4)
    for y in (150, 168, 186):
        i.gap((246 + (y - 150) * 0.28, y), (294, y - 8), t=2)
    i.shade(186, (284, 102), (394, 102), (394, 113), (284, 113)); i.shade(176, (160, 140), (188, 140), (172, 184), (144, 183))
    i.shade(196, (178, 52), (242, 52), (242, 63), (178, 63))
    return i


def shotgun():
    i = Icon()
    i.add((10, 104), (22, 98), (128, 84), (166, 84), (166, 112), (140, 122), (118, 122), (24, 160), (12, 158))  # stock
    i.add((168, 76), (286, 76), (292, 84), (292, 116), (250, 120), (168, 118))               # receiver
    i.box(294, 78, 498, 89); i.add((484, 70), (492, 70), (494, 79), (480, 79))               # barrel, bead
    i.add((294, 93), (466, 93), (470, 97), (470, 103), (466, 107), (294, 107))               # tube magazine
    i.add((334, 91), (430, 91), (436, 97), (436, 113), (428, 120), (336, 120), (330, 112), (330, 97))  # pump
    i.guard((248, 118), (246, 144), (236, 152), (204, 152), (190, 140), (176, 120), t=5.5)
    i.bar((216, 118), (219, 132), (213, 143), t=5.5)
    i.gap((167, 76), (167, 120), t=2.8); i.gap((224, 84), (280, 84), (280, 100), (224, 100), (224, 84), t=2.4)
    i.gap((330, 91), (436, 91), t=2.2); i.gap((330, 110), (330, 91), t=2.2); i.gap((437, 91), (437, 112), t=2.2)
    for k in range(9):
        i.gap((342 + k * 10.5, 97), (342 + k * 10.5, 114), t=2.6)
    i.gap((24, 99), (27, 158), t=2.8)
    i.shade(178, (30, 104), (130, 90), (162, 90), (162, 108), (116, 117), (30, 152))
    return i


def mg():
    i = Icon()
    i.add((8, 86), (22, 80), (112, 84), (112, 120), (78, 124), (26, 152), (10, 150))         # stock
    i.add((114, 72), (296, 72), (302, 80), (302, 124), (114, 124))                           # receiver
    i.add((150, 58), (284, 58), (294, 70), (144, 70))                                        # feed cover
    i.add((306, 82), (388, 82), (392, 88), (392, 112), (306, 112))                           # handguard
    i.box(394, 90, 486, 101); i.add((472, 85), (504, 85), (504, 106), (472, 106))            # barrel
    i.box(330, 106, 458, 112)                                                                # gas tube
    i.bar((216, 58), (228, 40), (288, 40), (296, 58), t=6)                                   # carry handle
    i.add((440, 62), (448, 62), (452, 91), (436, 91))
    i.add((134, 124), (176, 124), (170, 142), (156, 190), (118, 188), (130, 148))            # grip
    i.guard((218, 124), (216, 150), (206, 157), (180, 157), (168, 148), t=5)
    i.bar((192, 124), (195, 138), (190, 148), t=5)
    i.add((222, 128), (304, 128), (310, 136), (310, 206), (302, 214), (228, 214), (220, 206))  # ammo box
    i.bar((420, 112), (392, 208), t=6); i.bar((428, 112), (456, 208), t=6)                   # bipod
    i.bar((382, 209), (400, 209), t=6); i.bar((448, 209), (466, 209), t=6)
    i.gap((114, 71), (300, 71), t=2.4); i.gap((112, 84), (112, 122), t=2.8); i.gap((216, 126), (312, 126), t=2.6)
    i.gap((128, 96), (290, 96), t=2.2); i.cut((34, 116), (84, 110), (40, 136))
    for k in range(5):
        i.gap((318 + k * 15, 90), (318 + k * 15, 104), t=4)
    i.gap((232, 150), (300, 150), t=2); i.gap((232, 190), (300, 190), t=2)
    i.shade(182, (228, 136), (304, 136), (304, 206), (228, 206)); i.shade(176, (136, 144), (166, 144), (152, 184), (124, 183))
    return i


def sniper():
    i = Icon()
    i.add((6, 102), (18, 96), (120, 98), (148, 104), (206, 104), (206, 130), (164, 132), (146, 148), (128, 192),
          (98, 190), (104, 152), (92, 136), (70, 136), (24, 158), (8, 156))                  # thumbhole stock
    i.cut((98, 114), (124, 112), (132, 120), (122, 132), (104, 126), curve=2)
    i.add((44, 88), (110, 88), (114, 95), (40, 95))                                          # cheek rest
    i.add((150, 88), (286, 88), (290, 94), (290, 102), (150, 102))                           # action
    i.add((208, 105), (350, 103), (356, 108), (350, 116), (240, 130), (208, 130))            # fore end
    i.box(290, 90, 472, 98); i.add((466, 86), (506, 86), (506, 102), (466, 102))             # barrel, brake
    i.add((118, 50), (154, 46), (154, 74), (118, 70)); i.box(152, 53, 262, 67)               # scope
    i.add((258, 53), (292, 42), (316, 42), (316, 78), (292, 78), (258, 67))
    i.add((192, 42), (214, 42), (214, 54), (192, 54))
    i.add((166, 66), (182, 66), (186, 89), (162, 89)); i.add((240, 66), (256, 66), (260, 89), (236, 89))
    i.guard((214, 130), (212, 150), (202, 156), (176, 156), (162, 142), t=5)
    i.bar((190, 131), (192, 142), (187, 150), t=4.5)
    i.add((220, 132), (256, 129), (258, 156), (222, 158))                                    # magazine
    i.bar((206, 96), (214, 112), (222, 118), t=5); i.disc(224, 120, 7)                       # bolt
    i.gap((150, 103), (290, 103), t=2.4); i.gap((218, 131), (260, 127), t=2.4)
    i.gap((472, 86), (472, 102), t=2.2); i.gap((486, 86), (486, 102), t=2.2)
    i.gap((154, 48), (154, 72), t=2); i.gap((290, 44), (290, 76), t=2); i.gap((20, 97), (22, 157), t=2.8)
    i.bar((330, 112), (306, 190), t=5); i.bar((336, 112), (360, 190), t=5)                   # bipod
    i.shade(180, (212, 110), (348, 107), (344, 113), (238, 126), (212, 126)); i.shade(180, (28, 106), (92, 106), (88, 130), (28, 150))
    return i


def melee():  # combat knife
    i = Icon()
    i.add((196, 107), (376, 107), (392, 113), (446, 119), (478, 129), (494, 138), (440, 149), (200, 150))  # clip point
    i.add((176, 88), (192, 88), (196, 98), (196, 160), (190, 170), (176, 170), (180, 130))   # guard
    i.add((30, 108), (44, 102), (172, 106), (174, 152), (110, 156), (44, 156), (30, 148), curve=1)  # handle
    i.add((14, 106), (30, 102), (30, 156), (14, 150))
    i.gap((30, 100), (30, 158), t=3); i.gap((174, 100), (174, 158), t=3)
    i.gap((210, 124), (400, 123), t=3)                                                       # fuller
    for k in range(8):
        i.gap((52 + k * 14, 106), (46 + k * 14, 154), t=3)
    for k in range(6):
        i.cut((212 + k * 14, 105), (224 + k * 14, 105), (218 + k * 14, 114))                 # saw back
    i.shade(168, (34, 100), (172, 100), (172, 160), (34, 160)); i.shade(214, (200, 138), (470, 136), (440, 150), (200, 152))
    return i


def thrown():  # fragmentation grenade
    i = Icon()
    body = [(256 + 62 * np.cos(t), 158 + 70 * np.sin(t)) for t in np.linspace(0, 2 * np.pi, 72, endpoint=False)]
    i.add(*body)
    i.add((228, 78), (284, 78), (288, 98), (224, 98)); i.add((234, 58), (280, 58), (284, 74), (230, 74))  # neck, fuze
    i.add((232, 46), (290, 46), (312, 60), (338, 118), (342, 158), (332, 162), (324, 122), (300, 72), (284, 62), (232, 62))  # lever
    cv2.circle(i.m, (206 * SS, 66 * SS), 19 * SS, 255, 5 * SS, cv2.LINE_AA)                  # pin ring
    i.bar((222, 64), (240, 66), t=5)
    i.gap((222, 76), (290, 76), t=2.6); i.gap((216, 99), (296, 99), t=2.8)
    for y in (124, 148, 172, 196):
        i.gap((190, y - 4), (256, y + 4), (322, y - 4), t=3)
    for x in (-38, -13, 13, 38):
        i.gap((256 + x * 0.75, 96), (256 + x * 1.12, 158), (256 + x * 0.75, 226), t=3)
    i.shade(206, (256, 90), (330, 90), (330, 234), (256, 234))
    return i


def heavy():  # shoulder rocket launcher, loaded
    i = Icon()
    i.add((12, 78), (54, 92), (54, 122), (12, 136))                                          # rear cone
    i.box(54, 94, 352, 120)                                                                  # tube
    i.add((128, 88), (236, 88), (236, 126), (128, 126))                                      # heat guard
    i.box(354, 98, 382, 116)
    i.add((382, 92), (406, 78), (440, 78), (494, 102), (502, 107), (494, 112), (440, 136), (406, 136), (382, 122))  # warhead
    i.add((232, 126), (266, 126), (260, 144), (252, 190), (222, 188), (230, 150))            # grips
    i.add((158, 126), (184, 126), (182, 178), (158, 176))
    i.guard((304, 121), (302, 148), (292, 155), (270, 155), (258, 148), t=5)
    i.bar((280, 121), (283, 136), (278, 146), t=5)
    i.add((252, 64), (312, 60), (314, 82), (252, 84)); i.add((270, 82), (290, 82), (294, 95), (266, 95))  # sight
    i.add((330, 72), (338, 72), (342, 95), (326, 95))
    i.gap((127, 86), (127, 128), t=2.6); i.gap((237, 86), (237, 128), t=2.6); i.gap((353, 92), (353, 122), t=2.6)
    i.gap((54, 90), (54, 124), t=2.6); i.gap((406, 76), (406, 138), t=2.6); i.gap((440, 76), (440, 138), t=2.6)
    for k in range(6):
        i.gap((142 + k * 16, 94), (142 + k * 16, 120), t=2.4)
    i.shade(178, (130, 90), (234, 90), (234, 124), (130, 124)); i.shade(206, (408, 108), (500, 107), (440, 136), (408, 136))
    return i


def unarmed():  # raised fist: four curled fingers, thumb folded across them
    i = Icon()
    i.add((166, 112), (300, 70), (352, 74), (354, 150), (346, 178), (324, 202), (318, 246), (206, 246), (200, 206),
          (176, 182), (164, 152), curve=3)                                                  # hand and wrist
    i.cut((190, 236), (336, 236), (336, 256), (190, 256))
    for x, top, w in ((187, 38, 44), (235, 28, 46), (283, 33, 45), (329, 47, 40)):          # fingers
        r = w / 2
        i.add((x - r - 4, top - 4), (x + r + 4, top - 4), (x + r + 4, 132), (x - r - 4, 132), curve=3)
    for x, top in ((211, 34), (259, 34), (307, 42)):                                        # between them
        i.gap((x, top - 14), (x, 138), t=5)
    i.cut((146, 124), (170, 108), (282, 112), (308, 128), (308, 152), (284, 168), (222, 172), (196, 196), (150, 186), curve=3)
    i.add((152, 132), (172, 116), (278, 119), (300, 132), (300, 148), (280, 160), (216, 165), (194, 190), (168, 186),
          (154, 164), curve=3)                                                              # thumb
    i.shade(206, (150, 188), (196, 193), (222, 170), (306, 158), (360, 140), (360, 256), (150, 256))
    return i


ICONS = {"unarmed": unarmed, "pistol": pistol, "smg": smg, "rifle": rifle, "shotgun": shotgun, "mg": mg,
         "sniper": sniper, "melee": melee, "thrown": thrown, "heavy": heavy, "other": pistol}


def write_tga(path, rgba):
    a = rgba[:, :, 3:4]
    small = cv2.resize(np.dstack([rgba[:, :, :3] * a, a]), (W // 2, H // 2), interpolation=cv2.INTER_AREA)
    small[:, :, :3] /= np.maximum(small[:, :, 3:4], 1e-4)
    rgba = small
    px = np.clip(rgba * 255 + 0.5, 0, 255).astype(np.uint8)
    head = bytearray(18)
    head[2], head[16], head[17] = 2, 32, 0x28  # uncompressed true colour, 32 bits, top-down
    head[12:14], head[14:16] = (W // 2).to_bytes(2, "little"), (H // 2).to_bytes(2, "little")
    path.write_bytes(bytes(head) + px[:, :, [2, 1, 0, 3]].tobytes())


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "runtime/shvi/coop_icons"
    out.mkdir(parents=True, exist_ok=True)
    tiles = []
    for name, draw in ICONS.items():
        rgba = draw().render()
        write_tga(out / f"{name}.tga", rgba)
        # Preview over the wheel's two slot colours: dark, and the picked player colour.
        for bg in ((18, 14, 12), (120, 200, 80)):
            a = rgba[:, :, 3:4]
            tiles.append((rgba[:, :, :3] * a * 255 + np.array(bg, np.float32) * (1 - a)).astype(np.uint8))
    if len(sys.argv) > 2:
        dark, small = tiles[0::2], []
        for d, p in zip(tiles[0::2], tiles[1::2]):  # the size they have on a 1080p screen
            small.append(np.hstack([cv2.resize(d, (96, 48), interpolation=cv2.INTER_AREA),
                                    cv2.resize(p, (96, 48), interpolation=cv2.INTER_AREA)]))
        while len(dark) % 3:
            dark.append(np.zeros_like(dark[0]))
        while len(small) % 8:
            small.append(np.zeros_like(small[0]))
        big = np.vstack([np.hstack(dark[k:k + 3]) for k in range(0, len(dark), 3)])
        row = np.vstack([np.hstack(small[k:k + 8]) for k in range(0, len(small), 8)])
        cv2.imwrite(sys.argv[2], np.vstack([big, row]))
    print(f"{len(ICONS)} icons -> {out}")


if __name__ == "__main__":
    main()
