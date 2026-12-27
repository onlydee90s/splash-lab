#!/usr/bin/env python3
import hashlib, json, os, subprocess, sys, tempfile, zipfile
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.path.join(ROOT, 'build/splash-lab-native')
fails = []
def check(name, cond):
    print(('PASS' if cond else 'FAIL'), name)
    if not cond: fails.append(name)

r = subprocess.run([BIN, '--selftest'], capture_output=True, text=True)
check('selftest (sha256/rot270 screen+touch/hitboxes)', r.returncode == 0 and 'PASS' in r.stdout)
r = subprocess.run([BIN, '--version'], capture_output=True, text=True)
check('version 0.3.1', '0.3.1' in r.stdout)

with tempfile.TemporaryDirectory() as td:
    src = os.path.join(td, 'fake-splash.data')
    data = bytes((i * 7) % 256 for i in range(4194304))  # 4 MiB partition, One+ confirmed
    open(src, 'wb').write(data)
    out = os.path.join(td, 'backup')
    r = subprocess.run([BIN, '--backup', src, out], capture_output=True, text=True)
    check('backup fake partition ok', r.returncode == 0 and 'BACKUP OK' in r.stdout)
    files = [f for f in os.listdir(out) if f.endswith('.data')]
    check('one backup file', len(files) == 1)
    if files:
        got = open(os.path.join(out, files[0]), 'rb').read()
        check('backup bytes identical', got == data)
        check('sha256 matches', hashlib.sha256(data).hexdigest() in r.stdout)
        side = open(os.path.join(out, files[0] + '.sha256')).read()
        check('sidecar sha+size', hashlib.sha256(data).hexdigest() in side and 'size=4194304' in side)
    # oversize guard: sparse 33MB source must be refused
    big = os.path.join(td, 'big.data')
    with open(big, 'wb') as f: f.truncate(33 * 1024 * 1024)
    r = subprocess.run([BIN, '--backup', big, out], capture_output=True, text=True)
    check('oversize source refused', r.returncode != 0)
    # missing source fails cleanly
    r = subprocess.run([BIN, '--backup', os.path.join(td, 'nope'), out], capture_output=True, text=True)
    check('missing source fails', r.returncode != 0)

src_c = open(os.path.join(ROOT, 'src/main.c')).read()
check('partition opened read-only', 'open(src,O_RDONLY)' in src_c)
check('no hardcoded partition device', '"/dev/mmcblk' not in src_c)
check('recovery refused by name', 'recoverysplash' in src_c and 'Refusing: that is the recovery' in src_c)
check('detection exact GPT PARTNAME only', 'PARTNAME=' in src_c and 'partition.txt' not in src_c and 'mmcblk%dp4' not in src_c)
check('MPC One+ model check', 'check_mpc_one_plus_root' in src_c and 'MPC One+ not identified' in src_c)
check('block size ioctl header+fallback (size -1 fix)', '#include <linux/fs.h>' in src_c and 'device_size_fd' in src_c and '/sys/class/block/%s/size' in src_c)
check('default splash rotation 270 (90 booted upside down)', '#define DEFAULT_SPLASH_ROT 270' in src_c and 'ROT=DEFAULT_SPLASH_ROT' in src_c)
check('knobs drawn + tap sides', 'draw_knob' in src_c and 'TAP KNOB SIDES' in open(os.path.join(ROOT,'tools/make_assets.py')).read())

# --- partition detection against fake sysfs/dev trees ---
def fake_tree(td, parts):
    sysroot, devroot = os.path.join(td,'sys'), os.path.join(td,'dev')
    for name, partname, sectors, dtype, removable in parts:
        bd = os.path.join(sysroot,'class/block',name); os.makedirs(bd)
        open(os.path.join(bd,'uevent'),'w').write(
            'MAJOR=179\n' + (f'PARTNAME={partname}\n' if partname else ''))
        if sectors is not None: open(os.path.join(bd,'size'),'w').write(str(sectors))
        disk = name.rsplit('p',1)[0]
        dd = os.path.join(sysroot,'class/block',disk)
        os.makedirs(os.path.join(dd,'device'), exist_ok=True)
        if dtype: open(os.path.join(dd,'device/type'),'w').write(dtype)
        if removable is not None: open(os.path.join(dd,'removable'),'w').write(str(removable))
        open(os.path.join(devroot,name) if os.path.isdir(devroot) else
             (os.makedirs(devroot) or os.path.join(devroot,name)),'w').write('x')
    return sysroot, devroot
def detect(sysroot, devroot):
    return subprocess.run([BIN,'--detect',sysroot,devroot],capture_output=True,text=True)
with tempfile.TemporaryDirectory() as td:
    # One+ case: internal eMMC is mmcblk0, SD card inserted as mmcblk1
    sr, dr = fake_tree(td, [('mmcblk0p4','splash',8192,'MMC',0),
                            ('mmcblk0p5','recoverysplash',8192,'MMC',0),
                            ('mmcblk1p1',None,60000000,'SD',1)])
    r = detect(sr,dr)
    check('detect PARTNAME splash on mmcblk0p4', r.returncode==0 and r.stdout.strip().endswith('/mmcblk0p4'))
with tempfile.TemporaryDirectory() as td:
    # no PARTNAME: partition-number fallback must refuse
    sr, dr = fake_tree(td, [('mmcblk1p4',None,8192,'MMC',0),
                            ('mmcblk2p4',None,8192,'SD',1)])
    r = detect(sr,dr)
    check('detect refuses partition-number fallback', r.returncode!=0)
with tempfile.TemporaryDirectory() as td:
    # GPT splash on SD must refuse
    sr, dr = fake_tree(td, [('mmcblk0p4','splash',8192,'SD',1)])
    r = detect(sr,dr)
    check('detect refuses GPT splash on SD', r.returncode!=0)
with tempfile.TemporaryDirectory() as td:
    # wrong size GPT splash must refuse
    sr, dr = fake_tree(td, [('mmcblk0p4','splash',8000,'MMC',0)])
    r = detect(sr,dr)
    check('detect refuses wrong-size GPT splash', r.returncode!=0)
with tempfile.TemporaryDirectory() as td:
    # model check: One+ accepted, other model refused
    sr, dr = fake_tree(td, [('mmcblk0p4','splash',8192,'MMC',0)])
    modelroot=os.path.join(td,'root'); os.makedirs(os.path.join(modelroot,'proc/device-tree'))
    open(os.path.join(modelroot,'proc/device-tree/model'),'wb').write(b'Akai MPC One+\0')
    r=subprocess.run([BIN,'--detect',sr,dr,modelroot],capture_output=True,text=True)
    check('model MPC One+ accepted', r.returncode==0 and r.stdout.strip().endswith('/mmcblk0p4'))
    open(os.path.join(modelroot,'proc/device-tree/model'),'wb').write(b'Akai MPC Live II\0')
    r=subprocess.run([BIN,'--detect',sr,dr,modelroot],capture_output=True,text=True)
    check('model other MPC refused', r.returncode!=0 and 'MPC One+ not identified' in r.stdout)
with tempfile.TemporaryDirectory() as td:
    # by-partlabel alone is not trusted without GPT PARTNAME
    sr, dr = fake_tree(td, [('mmcblk0p4',None,8192,'MMC',0)])
    os.makedirs(os.path.join(dr,'disk/by-partlabel'))
    os.symlink('../../mmcblk0p4', os.path.join(dr,'disk/by-partlabel/splash'))
    r = detect(sr,dr)
    check('detect refuses by-partlabel without GPT name', r.returncode!=0)
with tempfile.TemporaryDirectory() as td:
    # nothing there -> clean failure
    sr, dr = fake_tree(td, [('mmcblk0p1','uboot',4096,'MMC',0)])
    r = detect(sr,dr)
    check('detect not-found fails cleanly', r.returncode!=0 and 'DETECT FAIL' in r.stdout)


# --- stage 2: compose / write / restore on a fake 4 MiB partition ---
import random
from PIL import Image as PILImage
with tempfile.TemporaryDirectory() as td:
    part = os.path.join(td, 'splash-partition.data')
    backup = os.path.join(td, 'backup-original.data')
    original = bytearray(random.Random(42).randbytes(4194304))
    open(part,'wb').write(original); open(backup,'wb').write(original)
    env = dict(os.environ, SPLASH_LAB_APPDIR=ROOT)
    # compose default gorilla splash, rotation 90 and 270 differ, size 4 MiB
    outs=[]
    for rot in ('90','270'):
        out=os.path.join(td,f'composed-{rot}.data')
        r=subprocess.run([BIN,'--compose',out,rot],capture_output=True,text=True,env=env)
        check(f'compose rot{rot} ok 4MiB', r.returncode==0 and os.path.getsize(out)==4194304)
        outs.append(open(out,'rb').read())
    check('compose rotations differ', outs[0]!=outs[1])
    check('compose padding zero', outs[0][4096000:]==bytes(98304))
    # write: image replaced, tail preserved from backup, readback verified by app
    r=subprocess.run([BIN,'--write',part,backup,'90'],capture_output=True,text=True,env=env)
    check('write ok', r.returncode==0 and 'WRITE OK' in r.stdout)
    after=open(part,'rb').read()
    check('write image == composed', after[:4096000]==outs[0][:4096000])
    check('write tail preserved from backup', after[4096000:]==bytes(original[4096000:]))
    # restore: byte-identical original
    r=subprocess.run([BIN,'--restore',part,backup],capture_output=True,text=True,env=env)
    check('restore ok', r.returncode==0 and 'RESTORE OK' in r.stdout)
    check('restore byte-identical', open(part,'rb').read()==bytes(original))
    # write refuses mismatched backup size
    bad=os.path.join(td,'bad-backup.data'); open(bad,'wb').write(b'x'*4096000)
    r=subprocess.run([BIN,'--write',part,bad,'90'],capture_output=True,text=True,env=env)
    check('write refuses wrong-size backup', r.returncode!=0)
    check('partition untouched after refusal', open(part,'rb').read()==bytes(original))
    # write refuses recovery-named target
    rec=os.path.join(td,'recoverysplash.data'); open(rec,'wb').write(original)
    r=subprocess.run([BIN,'--write',rec,backup,'90'],capture_output=True,text=True,env=env)
    check('write refuses recovery partition', r.returncode!=0 and open(rec,'rb').read()==bytes(original))
    # card artwork: PNG (photo-like, filters+deflate) and BMP decode pixel-exact
    img=PILImage.frombytes('RGB',(320,200),random.Random(7).randbytes(320*200*3))
    png=os.path.join(td,'wall.png'); img.save(png)
    raw=os.path.join(td,'wall.rgba')
    r=subprocess.run([BIN,'--decode',png,raw],capture_output=True,text=True,env=env)
    expect=b''.join(bytes([p[0],p[1],p[2],255]) for p in img.getdata())
    check('PNG decode pixel-exact', r.returncode==0 and open(raw,'rb').read()==expect)
    bmp=os.path.join(td,'wall.bmp'); img.save(bmp)
    r=subprocess.run([BIN,'--decode',bmp,raw],capture_output=True,text=True,env=env)
    check('BMP decode pixel-exact', r.returncode==0 and open(raw,'rb').read()==expect)
    # JPG baseline + progressive + grayscale decode (lossy: compare vs PIL decode)
    def jpg_close(name, path, ref):
        r=subprocess.run([BIN,'--decode',path,raw],capture_output=True,text=True,env=env)
        if r.returncode!=0: check(name, False); return
        got=open(raw,'rb').read()
        exp=b''.join(bytes([p[0],p[1],p[2],255]) for p in ref.getdata())
        ok=len(got)==len(exp) and max(abs(a-b) for a,b in zip(got,exp))<=3
        check(name, ok)
    jpg=os.path.join(td,'wall.jpg'); img.save(jpg,quality=92)
    jpg_close('JPG baseline decode', jpg, PILImage.open(jpg).convert('RGB'))
    jpgp=os.path.join(td,'wall-prog.jpg'); img.save(jpgp,quality=92,progressive=True)
    jpg_close('JPG progressive decode', jpgp, PILImage.open(jpgp).convert('RGB'))
    gray=img.convert('L'); jpgg=os.path.join(td,'wall-gray.jpg'); gray.save(jpgg,quality=92)
    jpg_close('JPG grayscale decode', jpgg, PILImage.open(jpgg).convert('RGB'))
    # EXIF orientation 6 (rotate 90 CW to view): stored 320x200 -> shown 200x320
    ex=PILImage.Exif(); ex[274]=6
    jpge=os.path.join(td,'wall-exif.jpg'); img.save(jpge,quality=95,exif=ex)
    r=subprocess.run([BIN,'--decode',jpge,raw],capture_output=True,text=True,env=env)
    check('JPG EXIF orientation applied', r.returncode==0 and os.path.getsize(raw)==200*320*4)
    # corrupt JPG refused cleanly
    badjpg=os.path.join(td,'bad.jpg'); open(badjpg,'wb').write(b'\xff\xd8\xff\xe0garbagegarbage')
    r=subprocess.run([BIN,'--decode',badjpg,raw],capture_output=True,text=True,env=env)
    check('corrupt JPG refused', r.returncode!=0)
    check('jpg decoder wired (stb, no refusal)', 'jpg_decode' in src_c and 'JPG not supported' not in src_c)
    # write with card JPG artwork (the user's MPC 1.jpg case)
    r=subprocess.run([BIN,'--write',part,backup,'270',jpg],capture_output=True,text=True,env=env)
    check('write card JPG ok', r.returncode==0 and open(part,'rb').read()[4096000:]==bytes(original[4096000:]))
    r=subprocess.run([BIN,'--restore',part,backup],capture_output=True,text=True,env=env)
    check('restore after JPG write', r.returncode==0 and open(part,'rb').read()==bytes(original))

    # --- extra formats: GIF/TGA/PPM/PGM/PBM/TIFF/QOI/ICO/PCX ---
    def decode_exact(name, path, ref):
        r=subprocess.run([BIN,'--decode',path,raw],capture_output=True,text=True,env=env)
        if r.returncode!=0: check(name, False); return
        got=open(raw,'rb').read()
        exp=b''.join(bytes([p[0],p[1],p[2],255]) for p in ref.convert('RGB').getdata())
        check(name, got==exp)
    gif=os.path.join(td,'wall.gif'); img.save(gif)
    decode_exact('GIF decode', gif, PILImage.open(gif))
    gif2=os.path.join(td,'wall-anim.gif')
    img.save(gif2,save_all=True,append_images=[img.transpose(PILImage.FLIP_LEFT_RIGHT)],duration=100,loop=0)
    decode_exact('GIF animated first frame', gif2, PILImage.open(gif2))
    badgif=os.path.join(td,'bad.gif'); open(badgif,'wb').write(b'GIF89a garbage')
    r=subprocess.run([BIN,'--decode',badgif,raw],capture_output=True,text=True,env=env)
    check('corrupt GIF refused', r.returncode!=0)
    tga=os.path.join(td,'wall.tga'); img.save(tga)
    decode_exact('TGA decode', tga, img)
    ppm=os.path.join(td,'wall.ppm'); img.save(ppm)
    decode_exact('PPM decode', ppm, img)
    pgm=os.path.join(td,'wall.pgm'); img.convert('L').save(pgm)
    decode_exact('PGM decode', pgm, PILImage.open(pgm))
    pbm=os.path.join(td,'wall.pbm'); img.convert('1').save(pbm)
    decode_exact('PBM decode', pbm, PILImage.open(pbm))
    ppma=os.path.join(td,'wall-ascii.ppm')
    open(ppma,'w').write('P3\n2 1\n255\n255 0 0  0 255 0\n')
    r=subprocess.run([BIN,'--decode',ppma,raw],capture_output=True,text=True,env=env)
    check('PPM ascii decode', r.returncode==0 and open(raw,'rb').read()==bytes([255,0,0,255,0,255,0,255]))
    for comp in (None,'tiff_lzw','packbits','tiff_deflate'):
        tif=os.path.join(td,f'wall-{comp}.tiff')
        img.save(tif,compression=comp) if comp else img.save(tif)
        decode_exact(f'TIFF {comp or "raw"} decode', tif, img)
    # QOI: hand-encoded with RGB ops
    qoi=os.path.join(td,'wall.qoi')
    with open(qoi,'wb') as f:
        f.write(b'qoif'+(320).to_bytes(4,'big')+(200).to_bytes(4,'big')+bytes([3,0]))
        for px in img.getdata(): f.write(bytes([0xFE,px[0],px[1],px[2]]))
        f.write(bytes([0,0,0,0,0,0,0,1]))
    decode_exact('QOI decode', qoi, img)
    ico=os.path.join(td,'wall.ico'); img.save(ico,sizes=[(64,40)])
    decode_exact('ICO decode', ico, PILImage.open(ico))
    pcx=os.path.join(td,'wall.pcx'); img.save(pcx)
    decode_exact('PCX decode', pcx, img)
    check('scan lists extra formats', all(x in src_c for x in ['".gif"','".tiff"','".tga"','".qoi"','".ico"','".pcx"','".ppm"','".psd"']))
    # write with GIF and TIFF artwork
    for name,path in [('GIF',gif),('TIFF',os.path.join(td,'wall-tiff_lzw.tiff'))]:
        r=subprocess.run([BIN,'--write',part,backup,'270',path],capture_output=True,text=True,env=env)
        check(f'write card {name} ok', r.returncode==0 and open(part,'rb').read()[4096000:]==bytes(original[4096000:]))
        r=subprocess.run([BIN,'--restore',part,backup],capture_output=True,text=True,env=env)
        check(f'restore after {name} write', r.returncode==0 and open(part,'rb').read()==bytes(original))
    # write with card PNG artwork
    r=subprocess.run([BIN,'--write',part,backup,'270',png],capture_output=True,text=True,env=env)
    check('write card PNG ok', r.returncode==0 and open(part,'rb').read()[4096000:]==bytes(original[4096000:]))
    r=subprocess.run([BIN,'--restore',part,backup],capture_output=True,text=True,env=env)
    check('restore after card write', r.returncode==0 and open(part,'rb').read()==bytes(original))

# --- 0.2.4 multi-image picker + default wallpaper ---
with tempfile.TemporaryDirectory() as td:
    app=os.path.join(td,'splash-lab')
    os.makedirs(os.path.join(app,'tapety')); os.makedirs(os.path.join(app,'backup'))
    os.makedirs(os.path.join(app,'assets'))
    for i,name in enumerate(['MPC 1.jpg','MPC 2.JPG','MPC 10.jpeg','aaa.png','UNDERDOG-default.jpg']):
        PILImage.new('RGB',(64,40),(i*40,20,30)).save(os.path.join(app,name))
    PILImage.new('RGB',(64,40),(9,9,9)).save(os.path.join(app,'tapety','zzz.jpg'))
    PILImage.new('RGB',(64,40),(1,1,1)).save(os.path.join(app,'button.png'))
    PILImage.new('RGB',(64,40),(2,2,2)).save(os.path.join(app,'backup','hidden.jpg'))
    PILImage.new('RGB',(64,40),(3,3,3)).save(os.path.join(app,'assets','sprite.png'))
    open(os.path.join(app,'notes.txt'),'w').write('x')
    r=subprocess.run([BIN,'--list-card',app],capture_output=True,text=True)
    lines=[l for l in r.stdout.splitlines() if l.startswith('CARD ') and '/' in l.split(' ')[1]]
    check('picker sees all JPGs + subfolder, skips backup/assets/icons',
          r.returncode==0 and 'count=6' in r.stdout and len(lines)==6
          and 'hidden.jpg' not in r.stdout and 'sprite.png' not in r.stdout
          and 'button.png' not in r.stdout)
    check('picker natural sort MPC 2 before MPC 10',
          r.stdout.index('MPC 2.JPG') < r.stdout.index('MPC 10.jpeg')
          and 'tapety/zzz.jpg' in r.stdout)
    r=subprocess.run([BIN,'--pick-card',app,'knnnnnpk'],capture_output=True,text=True)
    picks=[l.split(' ',2)[2] for l in r.stdout.splitlines() if l.startswith('PICK ')]
    check('picker cycles next/prev/keep through every image',
          picks==['aaa.png','MPC 1.jpg','MPC 2.JPG','MPC 10.jpeg',
                  'tapety/zzz.jpg','UNDERDOG-default.jpg','tapety/zzz.jpg','tapety/zzz.jpg'])
    # rescan on every tap: a file added after first pick is picked up
    PILImage.new('RGB',(64,40),(7,7,7)).save(os.path.join(app,'mmm.jpg'))
    r=subprocess.run([BIN,'--list-card',app],capture_output=True,text=True)
    check('picker rescans (new file appears)', 'count=7' in r.stdout and 'mmm.jpg' in r.stdout)
dw=os.path.join(ROOT,'assets/default-wallpaper.jpg')
check('default wallpaper 1280x800', os.path.exists(dw) and PILImage.open(dw).size==(1280,800))
with tempfile.TemporaryDirectory() as td:
    raw=os.path.join(td,'dw.rgba')
    r=subprocess.run([BIN,'--decode',dw,raw],capture_output=True,text=True)
    check('default wallpaper decodes in app', r.returncode==0 and '1280x800' in r.stdout)
check('default wallpaper preselected on start',
      'UNDERDOG-default.jpg' in src_c and 'select_card_file(0)' in src_c)
check('picker counter in UI', 'FROM SD / USB CARD' in src_c and 'image %d of %d' in src_c)

lj = json.load(open(os.path.join(ROOT, 'launcher.json')))
check('launcher.json fields', lj['name'] == 'SPLASH LAB' and lj['file32'] == 'splash-lab.sh' and lj['file64'] == 'splash-lab.sh')
sh = open(os.path.join(ROOT, 'splash-lab.sh')).read()
check('wrapper copies to /tmp + chmod + stops/restarts MPC', '/tmp/splash-lab-run' in sh and 'chmod 755' in sh and 'systemctl stop acvs.service' in sh and 'systemctl start acvs.service' in sh)
check('button.png 256x256', open(os.path.join(ROOT,'button.png'),'rb').read(24)[16:24] == (256).to_bytes(4,'big')+(256).to_bytes(4,'big'))
check('button.png == assets/icon.png', open(os.path.join(ROOT,'button.png'),'rb').read() == open(os.path.join(ROOT,'assets/icon.png'),'rb').read())
from PIL import Image as _Im
_ic = _Im.open(os.path.join(ROOT,'button.png')).convert('RGB')
_corners = [_ic.getpixel(xy) for xy in [(2,2),(253,2),(2,253),(253,253)]]
check('icon full-bleed (no slate padding/frame)', all(c != (24,29,35) for c in _corners) and _ic.getpixel((128,128)) != (24,29,35))
for f, magic in [('splash-lab-arm32', b'\x7fELF\x01'), ('splash-lab-arm64', b'\x7fELF\x02')]:
    p = os.path.join(ROOT, 'dist/splash-lab', f)
    check(f + ' ELF class', os.path.exists(p) and open(p, 'rb').read(5) == magic)
    check(f + ' executable', os.access(p, os.X_OK))
check('screen asset size', os.path.getsize(os.path.join(ROOT, 'assets/screen.bgra')) == 4096000)
layout = json.load(open(os.path.join(ROOT, 'assets/layout.json')))
check('backup/write boxes disjoint', layout['hit']['backup'][3] <= layout['hit']['write'][1])

zpath = os.path.join(ROOT, 'dist/underdog-splash-lab-launcher-0.3.1.zip')
if os.path.exists(zpath):
    z = zipfile.ZipFile(zpath)
    names = z.namelist()
    check('zip testzip', z.testzip() is None)
    check('zip one folder + launcher.json', all(n.startswith('splash-lab/') for n in names)
          and 'splash-lab/launcher.json' in names)
    check('zip has both binaries+assets', all(('splash-lab/' + f) in names for f in
          ['splash-lab.sh', 'button.png', 'splash-lab-arm32', 'splash-lab-arm64', 'assets/screen.bgra', 'assets/font.raw', 'assets/gorilla.rgba', 'assets/text_underdog.rgba', 'assets/text_splashlab.rgba', 'INSTALL.txt', 'LICENSE', 'THIRD_PARTY_NOTICES.md', 'rotation.txt', 'touch_rotation.txt', 'UNDERDOG-default.jpg']))
else:
    check('zip exists', False)

check('rotation overrides 270 screen+touch', open(os.path.join(ROOT,'rotation.txt')).read().strip()=='270' and open(os.path.join(ROOT,'touch_rotation.txt')).read().strip()=='270')
print('FAILURES:', fails if fails else 'none')
sys.exit(1 if fails else 0)
