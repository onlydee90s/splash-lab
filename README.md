# UNDERDOG SPLASH LAB 0.3.1 — MPC launcher app (stage 2: write + restore)

A launcher app for **MPC One+ only**, MPC OS 3.11+ (tile in the Mode menu, like Plugin Manager).
Full-screen MAG panel, English, suite knobs (tap knob sides).

**Stage 2 unlocks WRITE SPLASH and RESTORE ORIGINAL** after a verified
backup. Hardware-confirmed on MPC One+ (2026-12-26): the splash partition
is **4 MiB (4,194,304 bytes)** — a 1280x800 RAW BGRA image (4,096,000 B)
plus a 98,304 B tail. WRITE preserves that tail byte-for-byte from the
backup, so only the image area changes.

Flow:
1. **BACKUP ORIGINAL** — reads the auto-detected `splash` partition
   (GPT name / by-partlabel, never the SD card, never recovery), saves a
   verified copy into `backup/` on the card with SHA-256 sidecar.
   An existing backup is found automatically on the next start.
2. **Artwork** — GORILLA / TEXT ONLY / FROM SD-USB CARD. Your own
   wallpaper: put **PNG, JPG, GIF, TIFF, TGA, BMP, QOI, ICO, PCX,
   PPM/PGM/PBM, PSD, HDR or PIC** files loose in the `splash-lab` folder
   or in a subfolder of it (1280x800 recommended, any size is
   fill-cropped, never stretched). The FROM CARD button shows how many
   images were found; tap it to pick, tap again for the next image
   (left side of the button = previous). The sticker/status show
   "image 2 of 7" and the file name. The folder is rescanned on every
   tap, so newly copied images appear without restarting. JPG (baseline + progressive,
   EXIF orientation honoured) is decoded in the app.
   Raw `.data` splash files (4,096,000 / 4,194,304 B) also load.
   Selectors: BG (Dark/Black/Cream/Orange), TEXT (UNDERDOG/SPLASH LAB/
   NONE), POSITION, SCALE. Preview updates live.
3. **Rotation check** — tap the preview to see your backup decoded at the
   current rotation (default 270 CW — hardware-confirmed on MPC One+:
   backup preview upright at 270, and writing at 90 booted upside down).
   If it looks upright, rotation is right; if upside down, tap ROTATION
   to flip to 90 CW and check again before writing.
4. **WRITE SPLASH** — asks twice (tap, then TAP AGAIN TO WRITE within
   30 s), writes only the detected splash partition, fsyncs, reads back
   and verifies SHA-256. A copy of what was written lands in
   `backup/splash-written-*.data`. Restart the MPC to see the new splash.
5. **RESTORE ORIGINAL** — same double-tap confirm, writes the backup
   back byte-for-byte and verifies by readback.

Safety (0.3.1): the app positively identifies an MPC One+ from the device
tree or ALSA card list and refuses other/unknown models before backup,
write or restore. The target must be the unique internal-eMMC partition
whose GPT partition name is exactly `splash`, exactly 4 MiB. There is no
user override and no partition-number fallback. WRITE/RESTORE stay locked
without a verified backup whose size equals the partition size; the
recovery splash is never selected; 15-minute idle auto-exit; log in the
app folder (`splash-lab.log`). This is not an official Akai feature —
writing the splash partition is unofficial, at your own risk, but the
verified backup + restore path is the way back.

0.1.2 fixed the upside-down screen/touch on MPC One+ (rotation 270).
0.1.3 bigger gorilla tile icon. 0.1.4 partition auto-detection.
0.3.1 Open MPC safety fixes: published 0.3.1 sources, MPC One+ model check, exact GPT `splash` partition only, no override/fallback, LICENSE and THIRD_PARTY_NOTICES.md in the zip.
0.3.0 GLUE-style panel, centered compact button labels, presets removed,
GLUE knobs with melted value pills, font atlas artifacts fixed.
0.2.6 new SPLASH LAB tile icon (full-bleed, 256x256).
0.2.5 default splash rotation 270 CW (0.2.4 wrote at 90 by default and
booted upside down on One+); ROTATION button still toggles 270/90.
Default wallpaper now has speaker stacks behind the gorilla.
0.2.4 multi-image picker + generated default wallpaper
(`UNDERDOG-default.jpg`, 1280x800 gorilla with UNDERDOG lettering,
preselected on start; delete it from the folder if unwanted): scans subfolders too, rescans on every tap,
image counter (2/7) + file name, prev/next, natural sort (MPC 2 before
MPC 10); 0.2.3 could look like it saw only one JPG.
0.2.3 stage 2: editor, card artwork (PNG/JPG/GIF/TIFF/TGA/BMP/QOI/ICO/
PCX/PNM/PSD/HDR/PIC), write + restore. WebP/AVIF/HEIC: save as PNG/JPG.
0.2.2 JPG support (baseline+progressive, EXIF orientation).
0.2.1 write partition-size fix + knobs.
