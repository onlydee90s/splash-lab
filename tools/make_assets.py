#!/usr/bin/env python3
"""SPLASH LAB launcher stage 1 — fullscreen 1280x800 MAG EN screen assets.
Layered: chassis / logo / sticker / preview / buttons / selectors / status.
No drop shadows. Suite-style knobs (user direction). English only."""
from PIL import Image, ImageDraw, ImageFont, ImageFilter
import numpy as np, os, json

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
S = 2
W, H = 1280 * S, 800 * S
GLUE = '/home/hatch/workspace/mpc-eq8/mpc-plugin-builder-sdk-main/plugins/GLUE'
FONTS = '/home/hatch/workspace/mpc-eq8/mpc-plugin-builder-sdk-main/tools/fonts'
SRC = '/home/hatch/workspace/proactivity/splash-mag-v3-en-src'
BLACK='TitilliumWeb-Black.ttf'; BOLD='TitilliumWeb-Bold.ttf'
SEMI='TitilliumWeb-SemiBold.ttf'; REG='TitilliumWeb-Regular.ttf'
def font(n,s): return ImageFont.truetype(os.path.join(FONTS,n), int(s*S))
def tracked(d,xy,text,fnt,fill,tr=0,anchor='la'):
    ws=[d.textlength(c,font=fnt) for c in text]; tot=sum(ws)+tr*S*(len(text)-1)
    x,y=xy[0]*S,xy[1]*S
    if anchor=='ma': x-=tot/2
    elif anchor=='ra': x-=tot
    for c,w in zip(text,ws): d.text((x,y),c,font=fnt,fill=fill); x+=w+tr*S
    return tot/S
def rrect(d,box,r,**kw): d.rounded_rectangle([v*S for v in box],radius=r*S,**kw)
def vgrad(size,top,bottom):
    w,h=size; t=np.linspace(0,1,h)[:,None,None]
    a=(np.array(top)[None,None,:]*(1-t)+np.array(bottom)[None,None,:]*t)
    return Image.fromarray(np.repeat(a,w,axis=1).astype(np.uint8),'RGBA')

# chassis: GLUE clean base, uniform cover-crop to 1280x800 (no stretch)
bg=Image.open(f'{GLUE}/art_src/clean_bg_base_v3.png').convert('RGBA')
scale=max(W/bg.width,H/bg.height)
bg=bg.resize((int(bg.width*scale),int(bg.height*scale)),Image.LANCZOS)
canvas=bg.crop(((bg.width-W)//2,(bg.height-H)//2,(bg.width-W)//2+W,(bg.height-H)//2+H))
d=ImageDraw.Draw(canvas)

# logo
logo=Image.open(f'{SRC}/02_logo_splash_lab.png').convert('RGBA')
lw=238; lh=int(lw*logo.height/logo.width)
canvas.alpha_composite(logo.resize((lw*S,lh*S),Image.LANCZOS),(56*S,24*S))
# sticker
# sticker vendored in assets/ (GLUE skins no longer carry preset_sticker.png)
st=Image.open(f'{ROOT}/assets/preset_sticker.png').convert('RGBA')
sw=440; sh=int(sw*st.height/st.width); sx,sy=420,34
canvas.alpha_composite(st.resize((sw*S,sh*S),Image.LANCZOS),(sx*S,sy*S))
d=ImageDraw.Draw(canvas)
tracked(d,(sx+sw/2,sy+sh/2-15),'GORILLA',font(BOLD,25),(247,220,111),3,'ma')
tracked(d,(640,116),'STAGE 2 — WRITE + RESTORE',font(BOLD,16),(255,138,42),2.5,'ma')

HIT={'preview':(404,196,880,484)}
def button(box,title,sub=None,state='off',key=None):
    x0,y0,x1,y1=box
    if key: HIT[key]=box
    cols={'on':((255,154,46,255),(238,108,16,255),(26,14,4,255),(90,44,8,255)),
          'disabled':((44,52,60,255),(30,36,43,255),(150,160,170,255),(110,120,130,255)),
          'off':((58,68,78,255),(38,46,54,255),(240,244,248,255),(160,172,184,255))}
    top,bot,tc,sc=cols[state]
    face=vgrad((int((x1-x0)*S),int((y1-y0)*S)),top,bot)
    m=Image.new('L',face.size,0); ImageDraw.Draw(m).rounded_rectangle([0,0,face.width-1,face.height-1],radius=9*S,fill=255)
    canvas.paste(face,(int(x0*S),int(y0*S)),m)
    dd=ImageDraw.Draw(canvas); rrect(dd,box,9,outline=(8,10,12,255),width=max(1,int(1.4*S)))
    dd.line([((x0+10)*S,(y0+1.6)*S),((x1-10)*S,(y0+1.6)*S)],fill=(255,255,255,70),width=S)
    if sub:
        tracked(dd,(x0+22,y0+10),title,font(BOLD,21),tc,1.2)
        dd.text(((x0+22)*S,(y0+40)*S),sub,font=font(REG,15),fill=sc)
    else:
        tracked(dd,((x0+x1)/2,(y0+y1)/2-14),title,font(BOLD,20),tc,1.5,'ma')
def section(x,y,text,x2):
    dd=ImageDraw.Draw(canvas)
    tracked(dd,(x,y),text,font(BOLD,15),(255,138,42),2.5)
    dd.line([(x*S,(y+24)*S),(x2*S,(y+24)*S)],fill=(255,255,255,36),width=S)

button((924,24,1240,92),'EXIT TO MPC',state='off',key='exit')
# left artwork
section(40,176,'ARTWORK',356)
button((40,216,356,280),'GORILLA',state='on',key='art_gorilla')
button((40,294,356,358),'TEXT ONLY',key='art_text')
button((40,372,356,436),'FROM SD / USB CARD',key='art_card')
d=ImageDraw.Draw(canvas)
d.text((40*S,452*S),'Your own image: app folder',font=font(REG,15),fill=(168,180,192,255))
d.text((40*S,480*S),'1280 x 800  -  RAW BGRA',font=font(SEMI,14),fill=(120,134,148,255))
button((40,516,356,580),'ROTATION: 270 CW',state='off',key='rotation')
d.text((40*S,592*S),'Tap preview: check backup',font=font(REG,15),fill=(168,180,192,255))
d.text((40*S,616*S),'orientation before writing.',font=font(REG,15),fill=(168,180,192,255))

# centre preview
section(392,150,'PREVIEW 1280 x 800',892)
scr=(392,184,892,496)
bezel=vgrad((int((scr[2]-scr[0])*S),int((scr[3]-scr[1])*S)),(52,60,68,255),(24,29,35,255))
m=Image.new('L',bezel.size,0); ImageDraw.Draw(m).rounded_rectangle([0,0,bezel.width-1,bezel.height-1],radius=12*S,fill=255)
canvas.paste(bezel,(scr[0]*S,scr[1]*S),m)
inner=(404,196,880,484)
splash=Image.new('RGBA',((inner[2]-inner[0])*S,(inner[3]-inner[1])*S),(16,13,12,255))
sd=ImageDraw.Draw(splash)
for yy in range(6,splash.height//S,13):
    for xx in range(6+(yy//13%2)*6,splash.width//S,13):
        sd.ellipse([xx*S-2,yy*S-2,xx*S+2,yy*S+2],fill=(52,42,36,255))
gor=Image.open('/home/hatch/workspace/underdog-splash-lab/assets/gorilla.png').convert('RGBA')
gh=232; gor_r=gor.resize((int(gh*gor.width/gor.height)*S,gh*S),Image.LANCZOS)
splash.alpha_composite(gor_r,((splash.width-gor_r.width)//2,8*S))
txt=Image.new('RGBA',splash.size,(0,0,0,0)); td=ImageDraw.Draw(txt)
tracked(td,(splash.width/S/2,238),'UNDERDOG',font(BLACK,40),(255,255,255,255),4,'ma')
splash.paste(vgrad(splash.size,(255,210,31,255),(232,125,28,255)),(0,0),txt.getchannel('A'))
im=Image.new('L',splash.size,0); ImageDraw.Draw(im).rounded_rectangle([0,0,splash.width-1,splash.height-1],radius=7*S,fill=255)
canvas.paste(splash,(inner[0]*S,inner[1]*S),im)
d=ImageDraw.Draw(canvas); rrect(d,scr,12,outline=(6,8,10,255),width=2*S)

# knobs BG / TEXT / POSITION / SCALE — bodies drawn dynamically by C
# (indicator rotates with value); asset carries labels + tick rings.
import math
sels=[('BG','Dark'),('TEXT','UNDERDOG'),('POSITION','Center'),('SCALE','100 %')]
for i,(lab,val) in enumerate(sels):
    x0=404+i*122; x1=x0+110; cx=(x0+x1)//2; cy=570
    HIT[f'sel{i}']=(x0,532,x1,632)
    tracked(d,(cx,514),lab,font(BOLD,15),(240,244,248),1.5,'ma')
    for k in range(11):
        a=math.radians(-225+27*k)
        r0,r1=37,42
        d.line([((cx+r0*math.cos(a))*S,(cy+r0*math.sin(a))*S),
                ((cx+r1*math.cos(a))*S,(cy+r1*math.sin(a))*S)],
               fill=(255,138,42,255),width=max(1,int(1.6*S)))
tracked(d,(642,646),'TAP KNOB SIDES TO CHANGE',font(SEMI,12),(150,162,176),1.2,'ma')

# right backup / write (stage 1: write+restore locked)
section(924,150,'BACKUP / WRITE',1240)
button((924,184,1240,262),'BACKUP ORIGINAL','read-only - save to this card',state='on',key='backup')
button((924,276,1240,354),'WRITE SPLASH','needs verified backup',state='off',key='write')
button((924,368,1240,446),'RESTORE ORIGINAL','from backup on card',state='off',key='restore')
# status recess: dynamic text drawn by C inside STATUS box
STATUS=(924,462,1240,604)
rrect(d,STATUS,9,fill=(14,17,20,255),outline=(0,0,0,255),width=S)
tracked(d,(924,618),'RECOVERY SPLASH: UNTOUCHED',font(BOLD,14),(120,220,140),1.2)
d.text((924*S,644*S),'Save your project before',font=font(REG,15),fill=(168,180,192,255))
d.text((924*S,668*S),'opening Splash Lab.',font=font(REG,15),fill=(168,180,192,255))

tracked(d,(640,726),'UNDERDOG',font(BLACK,18),(255,122,26),3,'ma')
tracked(d,(1240,726),'v0.2.6 STAGE 2',font(SEMI,13),(190,200,210),1,'ra')
tracked(d,(40,726),'BACKUP FIRST - WRITE ASKS TWICE - RECOVERY UNTOUCHED',font(SEMI,13),(150,162,176),1)

out=canvas.resize((1280,800),Image.LANCZOS).convert('RGB')
os.makedirs(f'{ROOT}/assets',exist_ok=True)
out.save(f'{ROOT}/assets/screen.png')
# BGRA raw for C blit
arr=np.asarray(out).astype(np.uint8)
bgra=np.dstack([arr[...,2],arr[...,1],arr[...,0],np.full(arr.shape[:2],255,np.uint8)])
bgra.tofile(f'{ROOT}/assets/screen.bgra')
json.dump({'hit':HIT,'status':STATUS},open(f'{ROOT}/assets/layout.json','w'),indent=1)
with open(f'{ROOT}/src/layout.h','w') as f:
    f.write('/* generated by tools/make_assets.py */\n#pragma once\n')
    for k,v in HIT.items():
        f.write(f'#define HIT_{k.upper()} {v[0]},{v[1]},{v[2]},{v[3]}\n')
    f.write(f'#define STATUS_BOX {STATUS[0]},{STATUS[1]},{STATUS[2]},{STATUS[3]}\n')

# font atlas: Titillium SemiBold 19px, ASCII 32..126, grayscale + metrics
# glyphs isolated per cell (tools/make_font.py): a wide glyph (@, M, W)
# must never bleed into the next cell - that was the A artifact
FS=19; fnt=ImageFont.truetype(os.path.join(FONTS,SEMI),FS)
chars=list(range(32,127)); cell_w,cell_h=20,26; cols=16; rows=(len(chars)+cols-1)//cols
atlas=Image.new('L',(cols*cell_w,rows*cell_h),0); adv=[]
for i,c in enumerate(chars):
    glyph=Image.new('L',(cell_w,cell_h),0); gd=ImageDraw.Draw(glyph)
    gd.text((0,0),chr(c),font=fnt,fill=255)
    atlas.paste(glyph,((i%cols)*cell_w,(i//cols)*cell_h))
    adv.append(int(round(gd.textlength(chr(c),font=fnt))))
atlas.save(f'{ROOT}/assets/font.png')
np.asarray(atlas).astype(np.uint8).tofile(f'{ROOT}/assets/font.raw')
with open(f'{ROOT}/src/font.h','w') as f:
    f.write(f'/* generated */\n#pragma once\n#define FONT_CELL_W {cell_w}\n#define FONT_CELL_H {cell_h}\n#define FONT_COLS {cols}\n')
    f.write('static const unsigned char FONT_ADV[95]={'+','.join(map(str,adv))+'};\n')

# tile icon 256x256: SPLASH LAB icon (0.2.6) full-bleed — no padding,
# no frame. Source is square 1024x1024, uniform scale, never stretched.
ICON_SRC='/home/hatch/workspace/underdog-icons-preview/icons/splash-lab-1024.png'
art=Image.open(ICON_SRC).convert('RGB')
assert art.width==art.height, art.size
icon=art.resize((256,256),Image.LANCZOS)
icon.save(f'{ROOT}/assets/icon.png')
icon.save(f'{ROOT}/button.png')
print('screen/icon/font/layout written', HIT)

# --- stage 2 sprites for C composition: gorilla + text, raw RGBA ---
gor_src=Image.open('/home/hatch/workspace/underdog-splash-lab/assets/gorilla.png').convert('RGBA')
gor_src.save(f'{ROOT}/assets/gorilla.png')
np.asarray(gor_src).astype(np.uint8).tofile(f'{ROOT}/assets/gorilla.rgba')
def text_sprite(text,fname):
    f=font(BLACK,118); tmp=Image.new('RGBA',(1600*S,240*S),(0,0,0,0)); td=ImageDraw.Draw(tmp)
    tracked(td,(800,18),text,f,(255,255,255,255),4,'ma')
    bbox=tmp.getchannel('A').getbbox(); tmp=tmp.crop(bbox)
    grad=vgrad(tmp.size,(255,210,31,255),(232,125,28,255))
    # red offset shadow
    sh=Image.new('RGBA',(tmp.width+10*S,tmp.height+10*S),(0,0,0,0))
    sh.paste(Image.new('RGBA',tmp.size,(193,39,27,255)),(5*S,5*S),tmp.getchannel('A'))
    sh.paste(grad,(0,0),tmp.getchannel('A'))
    sh=sh.resize((sh.width//S,sh.height//S),Image.LANCZOS)
    sh.save(f'{ROOT}/assets/{fname}.png')
    np.asarray(sh).astype(np.uint8).tofile(f'{ROOT}/assets/{fname}.rgba')
    return sh.size
gu=text_sprite('UNDERDOG','text_underdog')
gs=text_sprite('SPLASH LAB','text_splashlab')
with open(f'{ROOT}/src/sprites.h','w') as f:
    f.write('/* generated by tools/make_assets.py */\n#pragma once\n')
    f.write(f'#define GORILLA_W {gor_src.width}\n#define GORILLA_H {gor_src.height}\n')
    f.write(f'#define TEXT_UNDERDOG_W {gu[0]}\n#define TEXT_UNDERDOG_H {gu[1]}\n')
    f.write(f'#define TEXT_SPLASHLAB_W {gs[0]}\n#define TEXT_SPLASHLAB_H {gs[1]}\n')
print('sprites', gor_src.size, gu, gs)

# default wallpaper (generated from the user's gorilla artwork E058421D,
# landscape 1280x800, UNDERDOG lettering baked in): shipped loose in the
# splash-lab folder as UNDERDOG-default.jpg and preselected on start.
_dw_src=f'{ROOT}/assets/default-wallpaper-src.webp'
if os.path.exists(_dw_src):
    _dw=Image.open(_dw_src).convert('RGB')
    assert _dw.size==(1280,800), _dw.size
    _dw.save(f'{ROOT}/assets/default-wallpaper.jpg',quality=92)
    print('default wallpaper written', _dw.size)
