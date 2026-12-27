#!/usr/bin/env python3
"""SPLASH LAB 0.3.1 base screen - exact GLUE climate (like STEM/BT LAB).
Real GLUE textures: chassis halftone/rust, riveted plates with whole
inner frame + pretty screws, melted BYPASS-structure buttons with LED,
UNDERDOG stencil melted into chassis at top, hazard strip 1:1 at the
bottom, version on the hazard. Left thematic decor (gorilla + splash
logo) from the very top edge behind the logo down to the hazard.
Layout/hitboxes unchanged from 0.2.6. Outputs screen.png/.bgra,
knob.rgba sprite for the runtime pointer."""
from PIL import Image, ImageDraw, ImageFont, ImageFilter, ImageEnhance
import numpy as np, os, json, math

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
W, H, HAZ = 1280, 800, 736
GLUE_DIR = "/home/hatch/workspace/mpc-eq8/mpc-plugin-builder-sdk-main/plugins/GLUE/"
F = "/home/hatch/workspace/mpc-eq8/mpc-plugin-builder-sdk-main/tools/fonts/"
SRC = "/home/hatch/workspace/proactivity/splash-mag-v3-en-src"
def font(n, s): return ImageFont.truetype(F + n, s)
bold = lambda s: font("TitilliumWeb-Bold.ttf", s)
black = lambda s: font("TitilliumWeb-Black.ttf", s)
semi = lambda s: font("TitilliumWeb-SemiBold.ttf", s)
reg = lambda s: font("TitilliumWeb-Regular.ttf", s)

glue = Image.open("/home/hatch/workspace/proactivity/glue-1.0.32-main.png").convert("RGB")
clean_bg = Image.open(GLUE_DIR + "art_src/clean_bg_base_v3.png").convert("RGB")
main_bg = Image.open(GLUE_DIR + "skins/main_bg.jpg").convert("RGB")
bypass_on = Image.open(GLUE_DIR + "skins/bypass_on.png").convert("RGBA")
bypass_off = Image.open(GLUE_DIR + "skins/bypass_off.png").convert("RGBA")
knob_strip = Image.open(GLUE_DIR + "skins/knob_v3.png").convert("RGBA")

def mirror_tile(patch, w, h):
    patch = patch.convert("RGB"); out = Image.new("RGB", (w, h)); pw, ph = patch.size
    for ty in range(0, h, ph):
        for tx in range(0, w, pw):
            tile = patch
            if (tx // pw) % 2: tile = tile.transpose(Image.FLIP_LEFT_RIGHT)
            if (ty // ph) % 2: tile = tile.transpose(Image.FLIP_TOP_BOTTOM)
            out.paste(tile, (tx, ty))
    return out
def textured(patch, w, h, bright=1.0, contrast=1.12, color=0.92):
    im = mirror_tile(patch, w, h)
    im = ImageEnhance.Contrast(im).enhance(contrast)
    im = ImageEnhance.Color(im).enhance(color)
    im = ImageEnhance.Brightness(im).enhance(bright)
    return im.filter(ImageFilter.UnsharpMask(2, 68, 2)).convert("RGBA")
CHASSIS_PATCH = clean_bg.crop((90, 70, 610, 470))
PLATE_PATCH = clean_bg.crop((620, 90, 1140, 490))
RECESS_PATCH = main_bg.crop((302, 290, 334, 306))

def clean_face(face, remove_led=False):
    im = face.convert("RGB"); a = np.asarray(im).astype(np.float32)
    rng = np.random.default_rng(7)
    grain = np.clip(rng.normal(0, 2.6, (42, 16, 3)), -7, 7).astype(np.float32)
    def rebuild(y0, y1, x0, x1, sample_cols):
        bases = np.array([np.median(a[y, sample_cols], axis=0) for y in range(y0, y1)], np.float32)
        k = np.array([1, 2, 3, 2, 1], np.float32); k /= k.sum()
        for c in range(3):
            bases[:, c] = np.convolve(np.pad(bases[:, c], 2, mode="edge"), k, mode="valid")
        for i, y in enumerate(range(y0, y1)):
            for x in range(x0, x1):
                a[y, x] = bases[i] + grain[(y - y0) % 42, (x - x0) % 16]
    rebuild(14, 57, 32, 178, list(range(12, 34)) + list(range(176, 192)))
    if remove_led: rebuild(6, 38, 166, 194, list(range(140, 166)))
    rebuild(9, 22, 11, 24, list(range(25, 32)))
    rebuild(45, 58, 11, 24, list(range(25, 32)))
    rebuild(45, 58, 184, 197, list(range(176, 183)))
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGB")
FACE_ON = clean_face(bypass_on, remove_led=True)
FACE_OFF = clean_face(bypass_off, remove_led=True)

def glue_button(face_rgb):
    btn = main_bg.crop((1028, 8, 1268, 106)).convert("RGBA")
    face = face_rgb.convert("RGBA")
    mask = Image.new("L", face.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle([10, 8, 197, 63], 10, fill=255)
    face.putalpha(mask.filter(ImageFilter.GaussianBlur(0.6)))
    btn.alpha_composite(face, (12, 13))
    ba = np.asarray(btn).astype(np.float32)
    left = ba[:, 9:22, :3][:, ::-1] * 0.82
    ba[:, 210:223, :3] = left * 0.88 + ba[:, 210:223, :3] * 0.12
    btn = Image.fromarray(np.clip(ba, 0, 255).astype(np.uint8), "RGBA")
    sil = Image.new("L", btn.size, 0)
    ImageDraw.Draw(sil).polygon([(22,9),(210,9),(223,22),(223,72),(210,85),(22,85),(9,72),(9,22)], fill=255)
    btn.putalpha(sil.filter(ImageFilter.GaussianBlur(0.7)))
    return btn
BUTTON_ON = glue_button(FACE_ON); BUTTON_OFF = glue_button(FACE_OFF)

def nine_slice(src, w, h, sl=48, sr=48, st=34, sb=34):
    tl, tr = min(sl, w // 3), min(sr, w // 3); tt, tb = min(st, h // 3), min(sb, h // 3)
    sw, sh = src.size
    xs = [(0, sl, 0, tl), (sl, sw - sr, tl, w - tr), (sw - sr, sw, w - tr, w)]
    ys = [(0, st, 0, tt), (st, sh - sb, tt, h - tb), (sh - sb, sh, h - tb, h)]
    out = Image.new("RGBA", (w, h))
    for sy0, sy1, dy0, dy1 in ys:
        for sx0, sx1, dx0, dx1 in xs:
            if dx1 > dx0 and dy1 > dy0:
                out.paste(src.crop((sx0, sy0, sx1, sy1)).resize((dx1-dx0, dy1-dy0), Image.LANCZOS), (dx0, dy0))
    return out

def make_screw_sprite(size=96):
    base = glue.crop((215, 293, 245, 323)).resize((size, size), Image.LANCZOS).convert("RGBA")
    a = np.asarray(base).astype(np.float32)
    yy, xx = np.mgrid[0:size, 0:size]; c = size / 2
    r = np.sqrt((xx-c+0.5)**2 + (yy-c+0.5)**2)
    rng = np.random.default_rng(3); grain = rng.normal(0, 4, (size, size, 1))
    light = 205 - 95*((xx+yy)/(2*size)) - 55*(r/(size/2))**2
    disc = np.clip(np.dstack([light, light*0.97, light*0.92]) + grain, 0, 255)
    m = np.clip((size*0.23 - r)/2 + 0.5, 0, 1)[..., None]
    a[..., :3] = a[..., :3]*(1-m) + disc*m
    base = Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGBA")
    d = ImageDraw.Draw(base); R = size*0.44
    d.ellipse([c-R, c-R, c+R, c+R], outline=(5,7,9,255), width=max(2, size//32))
    d.arc([c-R+2, c-R+2, c+R-2, c+R-2], 150, 330, fill=(235,240,242,140), width=max(2, size//40))
    d.arc([c-R+2, c-R+2, c+R-2, c+R-2], 25, 140, fill=(10,12,14,170), width=max(2, size//40))
    L, Wd = size*0.20, size*0.055
    for dy, col in [(size*0.016, (225,230,232,200)), (0, (12,13,15,255))]:
        d.rounded_rectangle([c-L, c-Wd+dy, c+L, c+Wd+dy], radius=Wd, fill=col)
        d.rounded_rectangle([c-Wd, c-L+dy, c+Wd, c+L+dy], radius=Wd, fill=col)
    mask = Image.new("L", (size, size), 0)
    ImageDraw.Draw(mask).ellipse([c-R-1, c-R-1, c+R+1, c+R+1], fill=255)
    base.putalpha(mask.filter(ImageFilter.GaussianBlur(size/96*0.7)))
    return base
SCREW = make_screw_sprite()
_kf = knob_strip.crop((0, 63*100, 100, 64*100))
KNOB = Image.new("RGBA", (100, 100), (0,0,0,0))
KNOB.paste(_kf.crop((0,0,50,100)), (0,0))
KNOB.paste(_kf.crop((0,0,50,100)).transpose(Image.FLIP_LEFT_RIGHT), (50,0))

# ---------- chassis ----------
ch = textured(CHASSIS_PATCH, W, H, bright=0.78, contrast=1.16)
shade = np.zeros((H, W), np.float32)
for y in range(H): shade[y, :] = 26*(1-y/H) - 10
yy, xx = np.mgrid[0:H, 0:W]
dist = np.sqrt(((xx-W/2)/(W*0.72))**2 + ((yy-H/2)/(H*0.78))**2)
shade -= np.clip(dist-0.55, 0, 1)*34
arr = np.asarray(ch.convert("RGB")).astype(np.float32) + shade[..., None]
ch = Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), "RGB").convert("RGBA")

# left thematic decor: gorilla from the very top edge behind the logo,
# down the left column to the hazard; plate sits over its lower part,
# decor ends clear of the plate frame/screws (x372).
gor = Image.open(f"{ROOT}/assets/gorilla.png").convert("RGBA")
gh = 560; gw = int(gh*gor.width/gor.height)
g = gor.resize((gw, gh), Image.LANCZOS)
g.putalpha(g.getchannel("A").point(lambda a: int(a*0.75)))
ch.alpha_composite(g, (-30, -6))
logo = Image.open(f"{SRC}/02_logo_splash_lab.png").convert("RGBA")
lw = 300; lh = int(lw*logo.height/logo.width)
ch.alpha_composite(logo.resize((lw, lh), Image.LANCZOS), (36, 8))

# UNDERDOG stencil melted into chassis, top centre
ud = glue.crop((486, 18, 854, 92)).convert("RGB")
ua = np.asarray(ud).astype(np.float32)
warm = ua[...,0]-ua[...,2]; lum = ua.mean(axis=2)
alpha = np.clip((warm-4)/34.0, 0, 1)*np.clip((lum-42)/55.0, 0, 1)
alpha = np.clip(alpha**0.8*1.12, 0, 1)
dog = np.clip(warm/20.0, 0, 1)*np.clip((lum-34)/38.0, 0, 1)
alpha[:, 292:] = np.maximum(alpha[:, 292:], np.clip(dog[:, 292:]*1.5, 0, 1))
ud_mask = Image.fromarray((alpha*255).astype(np.uint8), "L").filter(ImageFilter.GaussianBlur(0.7))
shadow = Image.new("RGBA", ud.size, (0,0,0,0))
shadow.putalpha(ud_mask.point(lambda a: int(a*0.55)))
ch.alpha_composite(shadow.filter(ImageFilter.GaussianBlur(2.2)), (423, 13))
ud_rgba = ud.convert("RGBA"); ud_rgba.putalpha(ud_mask)
ch.alpha_composite(ud_rgba, (420, 10))

d = ImageDraw.Draw(ch, "RGBA")
def ctext(cx, cy, t, f, fill=(238,242,244,255), ls=0):
    if ls == 0: d.text((cx, cy), t, font=f, fill=fill, anchor="mm"); return
    w = sum(d.textlength(c, font=f) for c in t) + ls*(len(t)-1); x = cx-w/2
    for c in t:
        d.text((x, cy), c, font=f, fill=fill, anchor="lm"); x += d.textlength(c, font=f)+ls

def ctext_tight(cx, cy, t, f, fill=(238,242,244,255)):
    """One compact centred line: no letter tracking, word gap halved."""
    words = t.split(' ')
    gap = d.textlength(' ', font=f) * 0.65
    widths = [d.textlength(w, font=f) for w in words]
    x = cx - (sum(widths) + gap*(len(words)-1)) / 2
    for w, ww in zip(words, widths):
        d.text((x, cy), w, font=f, fill=fill, anchor="lm"); x += ww + gap
def screw(x, y, r=11):
    sh = Image.new("RGBA", (2*r, 2*r), (0,0,0,0))
    ImageDraw.Draw(sh).ellipse([1,2,2*r-1,2*r], fill=(0,0,0,150))
    ch.alpha_composite(sh.filter(ImageFilter.GaussianBlur(1.5)), (x-r, y-r+1))
    ch.alpha_composite(SCREW.resize((2*r, 2*r), Image.LANCZOS), (x-r, y-r))
    globals()['d'] = ImageDraw.Draw(ch, "RGBA")
def plate(x, y, w, h, r=12):
    sh = Image.new("RGBA", (w+16, h+16), (0,0,0,0))
    ImageDraw.Draw(sh).rounded_rectangle([8,11,w+7,h+9], r, fill=(0,0,0,165))
    ch.alpha_composite(sh.filter(ImageFilter.GaussianBlur(4)), (x-5, y-3))
    face = textured(PLATE_PATCH.crop((x%260, y%200, x%260+260, y%200+200)), w, h, bright=0.94, contrast=1.14)
    a = np.asarray(face.convert("RGB")).astype(np.float32)
    for j in range(h): a[j] *= 1.06-0.16*j/max(h-1,1)
    face = Image.fromarray(np.clip(a,0,255).astype(np.uint8), "RGB").convert("RGBA")
    m = Image.new("L", (w,h), 0); ImageDraw.Draw(m).rounded_rectangle([0,0,w-1,h-1], r, fill=255)
    face.putalpha(m); ch.alpha_composite(face, (x,y))
    dd = ImageDraw.Draw(ch, "RGBA")
    dd.rounded_rectangle([x,y,x+w-1,y+h-1], r, outline=(8,11,13,255), width=3)
    dd.line([x+r,y+3,x+w-r,y+3], fill=(190,205,215,110), width=2)
    dd.line([x+r,y+h-4,x+w-r,y+h-4], fill=(0,0,0,150), width=2)
    dd.rounded_rectangle([x+6,y+6,x+w-7,y+h-7], max(r-4,4), outline=(190,205,215,110), width=1)
    globals()['d'] = dd
    for sx, sy in [(x+24,y+24),(x+w-24,y+24),(x+24,y+h-24),(x+w-24,y+h-24)]: screw(sx, sy)
def recess(x, y, w, h, r=10):
    face = textured(RECESS_PATCH, w, h, bright=1.05, contrast=1.1)
    a = np.asarray(face.convert("RGB")).astype(np.float32)
    for j in range(h): a[j] *= 0.82+0.30*j/max(h-1,1)
    face = Image.fromarray(np.clip(a,0,255).astype(np.uint8), "RGB").convert("RGBA")
    m = Image.new("L", (w,h), 0); ImageDraw.Draw(m).rounded_rectangle([0,0,w-1,h-1], r, fill=255)
    face.putalpha(m); ch.alpha_composite(face, (x,y))
    dd = ImageDraw.Draw(ch, "RGBA")
    dd.rounded_rectangle([x,y,x+w-1,y+h-1], r, outline=(3,5,7,255), width=2)
    dd.line([x+r,y+2,x+w-r,y+2], fill=(0,0,0,200), width=2)
    dd.line([x+r,y+h-3,x+w-r,y+h-3], fill=(120,140,152,110), width=2)
    globals()['d'] = dd
def _slice_dest(s, src_len, dst_len, c0, c1):
    tc0 = min(c0, dst_len//3); tc1 = min(src_len-c1, dst_len//3)
    if s < c0: return s*tc0/c0
    if s > c1: return dst_len-tc1+(s-c1)*tc1/(src_len-c1)
    return tc0+(s-c0)*(dst_len-tc0-tc1)/(c1-c0)
def draw_led(x, y, w, h):
    fx1 = _slice_dest(209,240,w,48,192); fy0 = _slice_dest(21,98,h,34,64); fy1 = _slice_dest(76,98,h,34,64)
    R = max(5.0, min(10.5, (fy1-fy0)*0.19)); margin = max(3.0, R*0.38)
    cx, cy = x+fx1-R-margin, y+fy0+R+margin*0.8
    SS = 4; size = int((2*R+6)*SS)
    a = np.zeros((size,size,4), np.float32)
    yy, xx = np.mgrid[0:size,0:size].astype(np.float32); c = size/2
    dx, dy = (xx-c)/SS, (yy-c)/SS; r = np.sqrt(dx*dx+dy*dy)
    sh = np.clip(1-np.sqrt(dx*dx+(dy-1.6)**2)/(R+1.5), 0, 1)
    a[...,3] = np.maximum(a[...,3], sh**1.6*110)
    ring = (r <= R) & (r > R*0.70)
    shade = 0.72+0.25*np.clip(dy/R,-1,1)+0.28*np.clip(dy/R,0,1)
    for i, base in enumerate((86,58,30)): a[...,i] = np.where(ring, base*shade, a[...,i])
    a[...,3] = np.where(ring, 255, a[...,3])
    dome = r <= R*0.70
    hd = np.sqrt((dx+R*0.20)**2+(dy+R*0.24)**2)/(R*0.95); t = np.clip(hd,0,1)
    stops = np.array([[255,246,205],[255,196,64],[246,140,18],[196,92,8]], np.float32)
    pos = t*3; lo = np.floor(pos).astype(int).clip(0,2); frac = (pos-lo)[...,None]
    dome_rgb = stops[lo]*(1-frac)+stops[lo+1]*frac
    for i in range(3): a[...,i] = np.where(dome, dome_rgb[...,i], a[...,i])
    a[...,3] = np.where(dome, 255, a[...,3])
    spec = np.sqrt((dx+R*0.26)**2+(dy+R*0.30)**2) < R*0.16
    for i, v in enumerate((255,252,238)): a[...,i] = np.where(spec, v, a[...,i])
    led = Image.fromarray(np.clip(a,0,255).astype(np.uint8), "RGBA").resize((size//SS, size//SS), Image.LANCZOS)
    ch.alpha_composite(led, (round(cx-led.width/2), round(cy-led.height/2)))
    globals()['d'] = ImageDraw.Draw(ch, "RGBA")
def melted(x, y, w, h, t, orange=False, fs=25, led=False, sub=None):
    btn = nine_slice(BUTTON_ON if orange else BUTTON_OFF, w, h)
    sh = Image.new("RGBA", (w+12, h+12), (0,0,0,0))
    ImageDraw.Draw(sh).rounded_rectangle([9*w/240+6, 9*h/98+6, 223*w/240+6, 85*h/98+6], 10, fill=(0,0,0,140))
    ch.alpha_composite(sh.filter(ImageFilter.GaussianBlur(3)), (x-3, y-2))
    ch.alpha_composite(btn, (x,y)); globals()['d'] = ImageDraw.Draw(ch, "RGBA")
    if led and orange: draw_led(x,y,w,h)
    if sub:
        ctext_tight(x+w/2, y+h/2-12, t, black(21), (24,16,8,255) if orange else (232,226,212,255))
        ctext_tight(x+w/2, y+h/2+12, sub, reg(15), (90,44,8,255) if orange else (160,172,184,255))
    elif t:
        cx, cy = x+w/2, y+h/2
        ctext_tight(cx+0.5, cy+1, t, black(fs), (255,200,130,110) if orange else (0,0,0,170))
        ctext_tight(cx, cy, t, black(fs), (24,16,8,255) if orange else (232,226,212,255))
def section(x, y, text, x2):
    d.text((x,y), text, font=bold(15), fill=(255,138,42,255))
    d.line([x,y+24,x2,y+24], fill=(255,255,255,36), width=1)

HIT = {'preview':(404,196,880,484),'exit':(924,24,1240,92),
 'art_gorilla':(40,216,356,280),'art_text':(40,294,356,358),'art_card':(40,372,356,436),
 'rotation':(40,516,356,580),'sel0':(404,532,514,632),'sel1':(526,532,636,632),
 'sel2':(648,532,758,632),'sel3':(770,532,880,632),
 'backup':(924,184,1240,262),'write':(924,276,1240,354),'restore':(924,368,1240,446)}
STATUS = (924,462,1240,604)

ctext(1082, 112, "STAGE 2 - WRITE + RESTORE", bold(14), (255,176,84,255), 1)
melted(924, 24, 316, 68, "EXIT TO MPC", orange=False, fs=20)

# two riveted plates
plate(24, 196, 348, 526)          # left ARTWORK plate
plate(384, 140, 872, 582)         # main plate
# dynamic artwork/rotation buttons drawn by runtime over plate
d.text((48, 452), "Your own image: app folder", font=reg(15), fill=(168,180,192,255))
d.text((48, 478), "1280 x 800  -  RAW BGRA", font=semi(14), fill=(120,134,148,255))
d.text((48, 592), "Tap preview: check backup", font=reg(15), fill=(168,180,192,255))
d.text((48, 616), "orientation before writing.", font=reg(15), fill=(168,180,192,255))
d.text((70, 656), "BACKUP FIRST", font=bold(15), fill=(255,176,84,255))
d.text((70, 680), "WRITE ASKS TWICE", font=bold(15), fill=(255,176,84,255))

# centre preview bezel on main plate
d.text((444, 152), "PREVIEW 1280 x 800", font=bold(15), fill=(255,138,42,255))
scr = (392,184,892,496)
recess(scr[0], scr[1], scr[2]-scr[0], scr[3]-scr[1], 12)
# knobs exactly like GLUE: orange arc ring + melted value pill extracted
# 1:1 from GLUE main_bg (knob centre 352,214, arc r~59, pill 292..412 x
# 276..314), disc+pointer from knob_v3 strip frames at runtime.
_arc_src = main_bg.crop((352-70, 214-70, 352+70, 214+70)).convert("RGBA")
_aa = np.asarray(_arc_src).astype(np.float32)
_yy, _xx = np.mgrid[0:140, 0:140]
_r = np.sqrt((_xx-69.5)**2 + (_yy-69.5)**2)
_aa[..., 3] = np.clip((69-_r)/2.5, 0, 1) * np.clip((_r-49)/2.5, 0, 1) * 255
# drop bright neutral pixels (GLUE label fragments above the arc)
_lum = _aa[..., :3].mean(axis=2); _warm = _aa[..., 0] - _aa[..., 2]
_aa[..., 3] = np.where((_lum > 110) & (_warm < 45), 0, _aa[..., 3])
ARC = Image.fromarray(np.clip(_aa, 0, 255).astype(np.uint8), "RGBA").resize((106, 106), Image.LANCZOS)
def make_pill(w=116, h=32):
    """Clean melted value pill built layer by layer (no extracted
    fragments): soft shadow, dark recessed face with vertical
    gradient, thin rim, top inner shadow, bottom highlight."""
    SS = 4
    im = Image.new("RGBA", (w*SS, h*SS), (0,0,0,0))
    dd = ImageDraw.Draw(im)
    dd.rounded_rectangle([2*SS, 3*SS, (w-2)*SS, (h-1)*SS], 8*SS, fill=(0,0,0,150))
    im = im.filter(ImageFilter.GaussianBlur(1.6*SS))
    face = Image.new("RGBA", (w*SS, h*SS), (0,0,0,0))
    fa = np.zeros((h*SS, w*SS, 4), np.float32)
    for j in range(h*SS):
        t = j/(h*SS-1)
        fa[j, :, 0] = 16+14*t; fa[j, :, 1] = 20+16*t; fa[j, :, 2] = 24+18*t
    fa[..., 3] = 255
    face = Image.fromarray(fa.astype(np.uint8), "RGBA")
    m = Image.new("L", (w*SS, h*SS), 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, w*SS-1, (h-3)*SS], 8*SS, fill=255)
    face.putalpha(m)
    im.alpha_composite(face, (0, 0))
    dd = ImageDraw.Draw(im)
    dd.rounded_rectangle([0, 0, w*SS-1, (h-3)*SS], 8*SS, outline=(6,8,10,255), width=2*SS)
    dd.rounded_rectangle([2*SS, 2*SS, (w-2)*SS-1, (h-5)*SS], 6*SS, outline=(150,168,182,70), width=SS)
    dd.line([10*SS, 3*SS, (w-10)*SS, 3*SS], fill=(0,0,0,170), width=2*SS)
    dd.line([10*SS, (h-5)*SS, (w-10)*SS, (h-5)*SS], fill=(170,190,205,90), width=SS)
    return im.resize((w, h), Image.LANCZOS)
PILL = make_pill()
for i, lab in enumerate(['BG','TEXT','POSITION','SCALE']):
    x0 = 404+i*122; cx = x0+55; cy = 570
    ctext(cx, 505, lab, bold(15), (240,244,248,255), 1)
    sh = Image.new("RGBA", (92,92), (0,0,0,0))
    ImageDraw.Draw(sh).ellipse([8,12,84,88], fill=(0,0,0,130))
    ch.alpha_composite(sh.filter(ImageFilter.GaussianBlur(3)), (cx-46, cy-44))
    ch.alpha_composite(ARC, (cx-53, cy-53))
    ch.alpha_composite(PILL, (cx-58, cy+55))
    d = ImageDraw.Draw(ch, "RGBA")
ctext(642, 668, "TAP KNOB SIDES TO CHANGE", semi(12), (150,162,176,255), 1)
ctext(642, 692, "RECOVERY SPLASH: UNTOUCHED", bold(14), (120,220,140,255), 1)

# right column on main plate
d.text((924, 152), "BACKUP / WRITE", font=bold(15), fill=(255,138,42,255))
melted(924, 184, 316, 78, "BACKUP ORIGINAL", orange=True, led=True, sub="read-only - save to this card")
recess(STATUS[0], STATUS[1], STATUS[2]-STATUS[0], STATUS[3]-STATUS[1], 9)
d.text((924, 618), "Save your project before", font=reg(15), fill=(168,180,192,255))
d.text((924, 642), "opening Splash Lab.", font=reg(15), fill=(168,180,192,255))

# slime drips from GLUE v6, empty areas only
def v6_slime(box):
    src = Image.open(GLUE_DIR + "art_src/preview-v6-glue.png").convert("RGB")
    reg_ = np.asarray(src.crop(box)).astype(np.float32)
    R,G,B = reg_[...,0], reg_[...,1], reg_[...,2]
    alpha = np.clip((G-np.maximum(R,B)-14)*7.0, 0, 255); alpha = np.where(G>55, alpha, 0)
    im = Image.fromarray(np.dstack([reg_, alpha]).astype(np.uint8), "RGBA")
    im.putalpha(im.split()[3].filter(ImageFilter.GaussianBlur(0.7)))
    return im
for box, scale, pos in [((250,0,430,105),0.7,(386,-30)), ((250,0,430,105),0.45,(820,96))]:
    layer = v6_slime(box); layer = layer.resize((round(layer.width*scale), round(layer.height*scale)), Image.LANCZOS)
    ch.alpha_composite(layer, pos)
d = ImageDraw.Draw(ch, "RGBA")

# hazard strip 1:1 full width + version on it
hz = glue.crop((0, 564, W, 564+(H-HAZ)))
ch.alpha_composite(hz.convert("RGBA"), (0, HAZ))
d = ImageDraw.Draw(ch, "RGBA")
d.rectangle([0, HAZ-3, W, HAZ], fill=(8,10,12,255))
d.text((23, H-29), "v0.3.1", font=semi(16), fill=(0,0,0,160), stroke_width=2, stroke_fill=(0,0,0,160))
d.text((22, H-30), "v0.3.1", font=semi(16), fill=(238,244,247,255), stroke_width=2, stroke_fill=(10,12,14,255))
d.rounded_rectangle([4,4,W-5,H-5], 18, outline=(8,11,13,255), width=5)

out = ch.convert("RGB")
out.save(f"{ROOT}/assets/screen.png")
arr = np.asarray(out).astype(np.uint8)
np.dstack([arr[...,2],arr[...,1],arr[...,0],np.full(arr.shape[:2],255,np.uint8)]).tofile(f"{ROOT}/assets/screen.bgra")
# knob sprite for runtime: 13 frames (frac 0..1) of the real GLUE
# knob_v3 strip, disc+pointer exactly as GLUE, 76x76 each
_frames = []
for _i in range(13):
    _f = round(_i/12*126)
    _frames.append(knob_strip.crop((0, _f*100, 100, _f*100+100)).resize((76, 76), Image.LANCZOS))
kn = Image.new("RGBA", (76, 76*13), (0,0,0,0))
for _i, _fr in enumerate(_frames): kn.alpha_composite(_fr, (0, _i*76))
np.asarray(kn).astype(np.uint8).tofile(f"{ROOT}/assets/knob.rgba")
json.dump({'hit':HIT,'status':STATUS}, open(f"{ROOT}/assets/layout.json","w"), indent=1)
with open(f"{ROOT}/src/layout.h","w") as f:
    f.write("/* generated by tools/make_screen_glue.py */\n#pragma once\n")
    for k,v in HIT.items(): f.write(f"#define HIT_{k.upper()} {v[0]},{v[1]},{v[2]},{v[3]}\n")
    f.write(f"#define STATUS_BOX {STATUS[0]},{STATUS[1]},{STATUS[2]},{STATUS[3]}\n")
# clean button faces into the runtime atlas (240x98 at 256,0 / 256,104),
# rebuilt from the cleaned GLUE BYPASS faces - no extracted fragments
atlas = Image.open(f"{ROOT}/assets/textures.png").convert("RGBA")
for _face, _ay in [(BUTTON_ON, 0), (BUTTON_OFF, 104)]:
    atlas.paste(Image.new("RGBA", (240, 98), (0,0,0,0)), (256, _ay))
    atlas.alpha_composite(_face.resize((240, 98), Image.LANCZOS), (256, _ay))
atlas.save(f"{ROOT}/assets/textures.png")
_ta = np.asarray(atlas).astype(np.uint8)
np.dstack([_ta[...,2],_ta[...,1],_ta[...,0],_ta[...,3]]).tofile(f"{ROOT}/assets/textures.bgra")
print("GLUE screen written")
