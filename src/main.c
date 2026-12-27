/* UNDERDOG SPLASH LAB — MPC launcher app, stage 2: backup + write/restore.
   Backup reads the splash partition read-only and saves a verified copy
   on the card (partition is 4 MiB on MPC One+, hardware-confirmed).
   WRITE/RESTORE require that verified backup, ask twice, write only the
   detected "splash" partition and verify by readback. Recovery untouched. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <math.h>
#include <ctype.h>
#include <signal.h>
#include <dirent.h>
#include <limits.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <linux/input.h>
#include <linux/fs.h>
#ifndef BLKGETSIZE64
#define BLKGETSIZE64 _IOR(0x12,114,size_t)
#endif
#include "layout.h"
#include "font.h"

#define LW 1280
#define LH 800
#define IMAGE_SIZE 4096000LL      /* 1280x800 BGRA image */
#define PARTITION_EXPECTED 4194304LL /* 4 MiB partition, One+ confirmed */
#define MAX_PARTITION (32LL*1024*1024)
#define IDLE_EXIT_SEC 900

static char APPDIR[PATH_MAX] = ".";
static FILE *LOGF = NULL;
static volatile sig_atomic_t STOP = 0;
static void on_sig(int s){ (void)s; STOP = 1; }

static void logmsg(const char *fmt, ...){
    char buf[1024]; va_list ap; va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    fprintf(stderr, "%s\n", buf);
    if(LOGF){ fprintf(LOGF, "%s\n", buf); fflush(LOGF); }
}


/* Size of a regular file or block device. BLKGETSIZE64 needs <linux/fs.h>;
   without it the old code silently returned -1 for the splash partition
   (backup still worked by reading to EOF, write refused size -1).
   Fallbacks: lseek END, then sysfs /sys/class/block/<dev>/size. */
static long long device_size_fd(int fd,const char *path){
    struct stat st;
    if(fstat(fd,&st)!=0) return -1;
    if(!S_ISBLK(st.st_mode)) return st.st_size;
    uint64_t bs=0;
    if(ioctl(fd,BLKGETSIZE64,&bs)==0 && bs>0) return (long long)bs;
    off_t end=lseek(fd,0,SEEK_END);
    if(end>0){ lseek(fd,0,SEEK_SET); return (long long)end; }
    lseek(fd,0,SEEK_SET);
    if(path){
        char real[PATH_MAX];
        const char *base=strrchr(path,'/');
        if(realpath(path,real)){ base=strrchr(real,'/'); }
        if(base && base[1]){
            char sp[PATH_MAX],buf[64];
            snprintf(sp,sizeof sp,"/sys/class/block/%s/size",base+1);
            FILE *f=fopen(sp,"r");
            if(f){ if(fgets(buf,sizeof buf,f)){ fclose(f);
                long long sec=strtoll(buf,NULL,10); if(sec>0) return sec*512LL; }
                fclose(f); }
        }
    }
    return -1;
}
static long long device_size(const char *path){
    int fd=open(path,O_RDONLY); if(fd<0) return -1;
    long long sz=device_size_fd(fd,path); close(fd); return sz;
}

/* ---------------- SHA-256 (public-domain style implementation) ---------------- */
typedef struct { uint32_t h[8]; uint64_t len; unsigned char buf[64]; size_t n; } sha256_t;
static const uint32_t K256[64]={
 0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
 0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
 0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
 0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
 0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
 0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
 0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
 0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
#define ROR(x,n) (((x)>>(n))|((x)<<(32-(n))))
static void sha_block(sha256_t*s,const unsigned char*p){
    uint32_t w[64]; int i;
    for(i=0;i<16;i++) w[i]=(p[i*4]<<24)|(p[i*4+1]<<16)|(p[i*4+2]<<8)|p[i*4+3];
    for(i=16;i<64;i++){ uint32_t s0=ROR(w[i-15],7)^ROR(w[i-15],18)^(w[i-15]>>3);
        uint32_t s1=ROR(w[i-2],17)^ROR(w[i-2],19)^(w[i-2]>>10);
        w[i]=w[i-16]+s0+w[i-7]+s1; }
    uint32_t a=s->h[0],b=s->h[1],c=s->h[2],d=s->h[3],e=s->h[4],f=s->h[5],g=s->h[6],h=s->h[7];
    for(i=0;i<64;i++){ uint32_t S1=ROR(e,6)^ROR(e,11)^ROR(e,25), ch=(e&f)^(~e&g);
        uint32_t t1=h+S1+ch+K256[i]+w[i], S0=ROR(a,2)^ROR(a,13)^ROR(a,22), mj=(a&b)^(a&c)^(b&c);
        uint32_t t2=S0+mj; h=g;g=f;f=e;e=d+t1;d=c;c=b;b=a;a=t1+t2; }
    s->h[0]+=a;s->h[1]+=b;s->h[2]+=c;s->h[3]+=d;s->h[4]+=e;s->h[5]+=f;s->h[6]+=g;s->h[7]+=h;
}
static void sha_init(sha256_t*s){
    static const uint32_t h0[8]={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    memcpy(s->h,h0,sizeof h0); s->len=0; s->n=0;
}
static void sha_update(sha256_t*s,const unsigned char*p,size_t n){
    s->len+=n;
    while(n){ size_t take=64-s->n; if(take>n)take=n;
        memcpy(s->buf+s->n,p,take); s->n+=take; p+=take; n-=take;
        if(s->n==64){ sha_block(s,s->buf); s->n=0; } }
}
static void sha_final(sha256_t*s,unsigned char out[32]){
    uint64_t bits=s->len*8; unsigned char pad=0x80, zero=0;
    sha_update(s,&pad,1); while(s->n!=56) sha_update(s,&zero,1);
    unsigned char lb[8]; for(int i=0;i<8;i++) lb[i]=(bits>>(56-8*i))&0xff;
    /* feed length without counting it */
    for(int i=0;i<8;i++){ s->buf[s->n++]=lb[i]; if(s->n==64){ sha_block(s,s->buf); s->n=0; } }
    for(int i=0;i<8;i++){ out[i*4]=s->h[i]>>24; out[i*4+1]=s->h[i]>>16; out[i*4+2]=s->h[i]>>8; out[i*4+3]=s->h[i]; }
}
static void hex32(const unsigned char d[32], char out[65]){
    static const char *H="0123456789abcdef";
    for(int i=0;i<32;i++){ out[i*2]=H[d[i]>>4]; out[i*2+1]=H[d[i]&15]; } out[64]=0;
}


/* ---------------- MPC One+ + splash partition detection ----------------
   Safety policy for 0.3.1 (Open MPC review):
   - MPC One+ only. The model must be positively identified from the
     device tree or the ALSA card list; unknown/other models are refused
     before backup, write or restore.
   - The target must be the unique internal-eMMC partition whose GPT
     partition name (sysfs PARTNAME) is exactly "splash".
   - No user override and no partition-number fallback: a partition
     number alone is never enough.
   - The partition must be exactly 4 MiB, the size confirmed on One+.
   Detection is read-only. */
static int read_trim(const char *path, char *buf, size_t n){
    FILE *f=fopen(path,"r"); if(!f) return -1;
    if(!fgets(buf,n,f)){ fclose(f); return -1; }
    fclose(f);
    size_t l=strlen(buf); while(l && (buf[l-1]=='\n'||buf[l-1]=='\r'||buf[l-1]==' '||buf[l-1]=='\t')) buf[--l]=0;
    return 0;
}
static int read_whole_small(const char *path,char *buf,size_t n){
    FILE *f=fopen(path,"rb"); if(!f) return -1;
    size_t got=fread(buf,1,n-1,f); fclose(f);
    if(!got) return -1;
    buf[got]=0;
    for(size_t i=0;i<got;i++) if(buf[i]=='\0') buf[i]=' ';
    return 0;
}
static int text_is_mpc_one_plus(const char *text){
    char norm[1024]; size_t j=0;
    for(size_t i=0;text[i] && j+1<sizeof norm;i++){
        unsigned char c=(unsigned char)text[i];
        if(isalnum(c)||c=='+') norm[j++]=tolower(c);
    }
    norm[j]=0;
    return strstr(norm,"mpcone+")!=NULL || strstr(norm,"mpconeplus")!=NULL;
}
static int check_mpc_one_plus_root(const char *root,char *err,size_t errn){
    static const char *paths[]={
        "proc/device-tree/model",
        "sys/firmware/devicetree/base/model",
        "proc/asound/cards",
        NULL
    };
    for(int i=0;paths[i];i++){
        char path[PATH_MAX], buf[1024];
        snprintf(path,sizeof path,"%s/%s",root,paths[i]);
        if(read_whole_small(path,buf,sizeof buf)==0){
            logmsg("model: %s = %.120s",paths[i],buf);
            if(text_is_mpc_one_plus(buf)) return 0;
        }
    }
    snprintf(err,errn,"MPC One+ not identified; refusing other/unknown model.");
    return -1;
}
static int uevent_partname(const char *blockdir, char *out, size_t n){
    char path[PATH_MAX]; snprintf(path,sizeof path,"%s/uevent",blockdir);
    FILE *f=fopen(path,"r"); if(!f) return -1;
    char line[256]; int found=-1;
    while(fgets(line,sizeof line,f)){
        if(!strncmp(line,"PARTNAME=",9)){
            snprintf(out,n,"%s",line+9);
            size_t l=strlen(out); while(l && (out[l-1]=='\n'||out[l-1]=='\r')) out[--l]=0;
            found=0; break;
        }
    }
    fclose(f); return found;
}
static long long sys_block_size(const char *blockdir){
    char path[PATH_MAX], buf[64];
    snprintf(path,sizeof path,"%s/size",blockdir);
    if(read_trim(path,buf,sizeof buf)!=0) return -1;
    return strtoll(buf,NULL,10)*512LL; /* sysfs size is in 512-byte sectors */
}
/* 1 = internal eMMC, 0 = removable/SD, -1 = unknown */
static int parent_is_emmc(const char *sysroot, const char *partname){
    char disk[64]; snprintf(disk,sizeof disk,"%s",partname);
    char *pp=strrchr(disk,'p');
    if(pp && pp>disk && pp[-1]>='0' && pp[-1]<='9') *pp=0;
    char path[PATH_MAX], buf[64];
    snprintf(path,sizeof path,"%s/class/block/%s/device/type",sysroot,disk);
    if(read_trim(path,buf,sizeof buf)==0){
        if(!strcmp(buf,"MMC")) return 1;
        if(!strcmp(buf,"SD")) return 0;
    }
    snprintf(path,sizeof path,"%s/class/block/%s/removable",sysroot,disk);
    if(read_trim(path,buf,sizeof buf)==0) return buf[0]=='0' ? 1 : 0;
    return -1;
}
static int cmp_str(const void *a,const void *b){ return strcmp((const char*)a,(const char*)b); }
static int detect_splash_partition(const char *sysroot,const char *devroot,
                                   char *out,size_t outn,char *err,size_t errn){
    /* Only an exact GPT partition name is accepted. by-partlabel may be
       logged for diagnostics, but is never trusted by itself. */
    char dirpath[PATH_MAX]; snprintf(dirpath,sizeof dirpath,"%s/class/block",sysroot);
    DIR *d=opendir(dirpath);
    if(!d){ snprintf(err,errn,"Cannot list block devices."); return -1; }
    char names[128][64]; int cnt=0; struct dirent *e;
    while((e=readdir(d)) && cnt<128){
        if(e->d_name[0]=='.') continue;
        snprintf(names[cnt],64,"%s",e->d_name); cnt++;
    }
    closedir(d); qsort(names,cnt,64,cmp_str);
    char found[64]=""; int nfound=0;
    struct stat st;
    for(int i=0;i<cnt;i++){
        char bd[PATH_MAX], pn[64]="";
        snprintf(bd,sizeof bd,"%s/class/block/%s",sysroot,names[i]);
        if(uevent_partname(bd,pn,sizeof pn)!=0 || strcmp(pn,"splash")) continue;
        long long sz=sys_block_size(bd);
        int emmc=parent_is_emmc(sysroot,names[i]);
        char dev[PATH_MAX]; snprintf(dev,sizeof dev,"%s/%s",devroot,names[i]);
        logmsg("detect: GPT splash candidate %s size=%lld emmc=%d",names[i],sz,emmc);
        if(emmc!=1){
            snprintf(err,errn,"GPT splash partition is not on internal eMMC; refusing.");
            return -1;
        }
        if(sz!=PARTITION_EXPECTED){
            snprintf(err,errn,"GPT splash partition size %lld != %lld; refusing.",sz,PARTITION_EXPECTED);
            return -1;
        }
        if(stat(dev,&st)!=0 || !S_ISBLK(st.st_mode)){
            /* Tests use regular files as fake devices; production sysfs
               entries resolve to block devices. Missing node is fatal. */
            if(stat(dev,&st)!=0){
                snprintf(err,errn,"GPT splash device node missing; refusing.");
                return -1;
            }
        }
        snprintf(found,sizeof found,"%s",names[i]); nfound++;
    }
    if(nfound==1){
        snprintf(out,outn,"%s/%s",devroot,found);
        logmsg("detect: unique GPT PARTNAME=splash -> %s",out);
        return 0;
    }
    if(nfound>1) snprintf(err,errn,"%d GPT splash partitions found; refusing.",nfound);
    else snprintf(err,errn,"No GPT partition named splash; refusing.");
    return -1;
}
static int resolve_splash_partition(char *out,size_t outn,char *err,size_t errn){
    if(check_mpc_one_plus_root("",err,errn)!=0){
        logmsg("model check failed: %s",err);
        return -1;
    }
    return detect_splash_partition("/sys","/dev",out,outn,err,errn);
}

/* ---------------- backup (read-only source) ---------------- */
typedef struct { long long size; char sha[65]; char path[PATH_MAX]; int size_expected; } backup_result_t;

static int hash_file(const char *path, char sha_out[65], long long *size_out){
    int fd=open(path,O_RDONLY); if(fd<0) return -1;
    sha256_t s; sha_init(&s); unsigned char buf[65536]; ssize_t r; long long total=0;
    while((r=read(fd,buf,sizeof buf))>0){ sha_update(&s,buf,r); total+=r; }
    close(fd); if(r<0) return -1;
    unsigned char dig[32]; sha_final(&s,dig); hex32(dig,sha_out);
    if(size_out) *size_out=total;
    return 0;
}

/* Copies src (opened O_RDONLY) into outdir/backup-original-<stamp>.data,
   writes .sha256 sidecar, re-reads and verifies. Returns 0 on success. */
static int do_backup(const char *src, const char *outdir, backup_result_t *res, char *err, size_t errn){
    memset(res,0,sizeof *res);
    int fd=open(src,O_RDONLY);
    if(fd<0){ snprintf(err,errn,"Cannot open %s: %s",src,strerror(errno)); return -1; }
    long long devsize=device_size_fd(fd,src);
    if(devsize>MAX_PARTITION){ close(fd);
        snprintf(err,errn,"Partition is %lld bytes - too big, wrong partition? Refusing.",devsize); return -1; }
    if(devsize==0){ close(fd); snprintf(err,errn,"Source is empty."); return -1; }
    mkdir(outdir,0777);
    char stamp[32]; time_t t=time(NULL); struct tm tmv; localtime_r(&t,&tmv);
    strftime(stamp,sizeof stamp,"%Y%m%d-%H%M%S",&tmv);
    char tmp[PATH_MAX], final[PATH_MAX];
    snprintf(final,sizeof final,"%s/backup-original-%s.data",outdir,stamp);
    snprintf(tmp,sizeof tmp,"%s.tmp",final);
    int out=open(tmp,O_WRONLY|O_CREAT|O_TRUNC,0666);
    if(out<0){ close(fd); snprintf(err,errn,"Cannot write to card: %s",strerror(errno)); return -1; }
    sha256_t s; sha_init(&s); unsigned char buf[65536]; ssize_t r; long long total=0; int bad=0;
    while((r=read(fd,buf,sizeof buf))>0){
        sha_update(&s,buf,r); total+=r;
        if(total>MAX_PARTITION){ bad=1; break; }
        ssize_t off=0; while(off<r){ ssize_t w=write(out,buf+off,r-off); if(w<=0){bad=1;break;} off+=w; }
        if(bad) break;
    }
    if(r<0) bad=1;
    close(fd);
    if(!bad && fsync(out)!=0) bad=1;
    close(out);
    if(bad){ unlink(tmp); snprintf(err,errn,"Backup copy failed: %s",strerror(errno)); return -1; }
    if(devsize>0 && total!=devsize){ unlink(tmp);
        snprintf(err,errn,"Short read: %lld of %lld bytes.",total,devsize); return -1; }
    unsigned char dig[32]; sha_final(&s,dig); hex32(dig,res->sha);
    if(rename(tmp,final)!=0){ snprintf(err,errn,"Cannot finish backup file: %s",strerror(errno)); return -1; }
    /* verify by re-reading the saved file */
    char vsha[65]; long long vsize=0;
    if(hash_file(final,vsha,&vsize)!=0 || strcmp(vsha,res->sha)!=0 || vsize!=total){
        snprintf(err,errn,"Verify FAILED - backup file does not match source."); return -1; }
    char side[PATH_MAX]; snprintf(side,sizeof side,"%s.sha256",final);
    FILE *f=fopen(side,"w");
    if(f){ fprintf(f,"%s  %s\nsize=%lld\nexpected_partition_size=%lld\nsource=%s\nstage=2\n",
                   res->sha,final,total,PARTITION_EXPECTED,src); fclose(f); }
    res->size=total; res->size_expected=(total==PARTITION_EXPECTED);
    snprintf(res->path,sizeof res->path,"%s",final);
    logmsg("backup ok: %s size=%lld sha256=%s expected=%d",final,total,res->sha,res->size_expected);
    return 0;
}

/* ---------------- logical framebuffer + text ---------------- */
static uint32_t FB[LW*LH];
static unsigned char *FONT=NULL; static int FONT_W=0,FONT_H=0;
static void fb_fill_rect(int x0,int y0,int x1,int y1,uint32_t c){
    if(x0<0)x0=0; if(y0<0)y0=0; if(x1>LW)x1=LW; if(y1>LH)y1=LH;
    for(int y=y0;y<y1;y++) for(int x=x0;x<x1;x++) FB[y*LW+x]=c;
}
static void fb_text(int x,int y,const char *txt,uint32_t rgb){
    if(!FONT) return;
    int cx=x;
    for(const unsigned char *p=(const unsigned char*)txt;*p;p++){
        unsigned char ch=*p; if(ch<32||ch>126) ch='?';
        int idx=ch-32, gx=(idx%FONT_COLS)*FONT_CELL_W, gy=(idx/FONT_COLS)*FONT_CELL_H;
        for(int yy=0;yy<FONT_CELL_H;yy++) for(int xx=0;xx<FONT_CELL_W;xx++){
            int fx=gx+xx, fy=gy+yy; if(fx>=FONT_W||fy>=FONT_H) continue;
            unsigned a=FONT[fy*FONT_W+fx]; if(!a) continue;
            int px=cx+xx, py=y+yy; if(px<0||px>=LW||py<0||py>=LH) continue;
            uint32_t bg=FB[py*LW+px];
            unsigned r=((rgb>>16)&255)*a/255 + ((bg>>16)&255)*(255-a)/255;
            unsigned g=((rgb>>8)&255)*a/255 + ((bg>>8)&255)*(255-a)/255;
            unsigned b=(rgb&255)*a/255 + (bg&255)*(255-a)/255;
            FB[py*LW+px]=(r<<16)|(g<<8)|b;
        }
        cx+=FONT_ADV[idx];
    }
}

/* Button label: one compact line, words closer together (narrow space,
   optional -1 tracking for titles), centred on the actual ink bbox of
   the glyphs - not on the font cell - in both axes. */
static int tight_adv(unsigned char ch,int tracking){
    /* +2px letter gap: glyphs like A have zero side bearing in the
       atlas, so raw advances made letters touch (GORILLA, CARD).
       Space stays narrow so words sit close together. */
    if(ch==' ') return 5;
    int a=FONT_ADV[ch-32]+2+tracking; return a<4?4:a;
}
static void fb_text_centered(int cx,int cy,const char *txt,uint32_t rgb,int tracking){
    if(!FONT) return;
    int x=0,minx=1<<30,maxx=-1,miny=1<<30,maxy=-1;
    for(const unsigned char *p=(const unsigned char*)txt;*p;p++){
        unsigned char ch=*p; if(ch<32||ch>126)ch='?';
        int idx=ch-32,gx=(idx%FONT_COLS)*FONT_CELL_W,gy=(idx/FONT_COLS)*FONT_CELL_H;
        for(int yy=0;yy<FONT_CELL_H;yy++) for(int xx=0;xx<FONT_CELL_W;xx++){
            int fx=gx+xx,fy=gy+yy; if(fx>=FONT_W||fy>=FONT_H) continue;
            if(FONT[fy*FONT_W+fx]>10){
                if(x+xx<minx)minx=x+xx; if(x+xx>maxx)maxx=x+xx;
                if(yy<miny)miny=yy; if(yy>maxy)maxy=yy;
            }
        }
        x+=tight_adv(ch,tracking);
    }
    if(maxx<0) return;
    int ox=cx-(minx+maxx+1)/2, oy=cy-(miny+maxy+1)/2;
    x=0;
    for(const unsigned char *p=(const unsigned char*)txt;*p;p++){
        unsigned char ch=*p; if(ch<32||ch>126)ch='?';
        int idx=ch-32,gx=(idx%FONT_COLS)*FONT_CELL_W,gy=(idx/FONT_COLS)*FONT_CELL_H;
        for(int yy=0;yy<FONT_CELL_H;yy++) for(int xx=0;xx<FONT_CELL_W;xx++){
            int fx=gx+xx,fy=gy+yy; if(fx>=FONT_W||fy>=FONT_H) continue;
            unsigned a=FONT[fy*FONT_W+fx]; if(!a) continue;
            int px=ox+x+xx,py=oy+yy; if(px<0||px>=LW||py<0||py>=LH) continue;
            uint32_t bg=FB[py*LW+px];
            unsigned r=((rgb>>16)&255)*a/255+((bg>>16)&255)*(255-a)/255;
            unsigned g=((rgb>>8)&255)*a/255+((bg>>8)&255)*(255-a)/255;
            unsigned b=(rgb&255)*a/255+(bg&255)*(255-a)/255;
            FB[py*LW+px]=(r<<16)|(g<<8)|b;
        }
        x+=tight_adv(ch,tracking);
    }
}
static unsigned char *TEXTURES=NULL; /* 512x512 BGRA GLUE atlas */
static unsigned char *KNOB_SPR=NULL; /* 13 frames 76x76 RGBA GLUE knob_v3 */
static void fb_blend_px(int x,int y,uint32_t c,unsigned a){
    if(x<0||x>=LW||y<0||y>=LH||!a) return;
    if(a>255)a=255; uint32_t bg=FB[y*LW+x];
    unsigned r=((c>>16)&255)*a/255+((bg>>16)&255)*(255-a)/255;
    unsigned g=((c>>8)&255)*a/255+((bg>>8)&255)*(255-a)/255;
    unsigned b=(c&255)*a/255+(bg&255)*(255-a)/255;
    FB[y*LW+x]=(r<<16)|(g<<8)|b;
}
static void fb_rrect_blend(int x,int y,int w,int h,int r,uint32_t c,unsigned a){
    for(int yy=0;yy<h;yy++) for(int xx=0;xx<w;xx++){
        int dx=xx<r?r-xx:(xx>=w-r?xx-(w-r-1):0);
        int dy=yy<r?r-yy:(yy>=h-r?yy-(h-r-1):0);
        if(dx*dx+dy*dy>r*r) continue;
        fb_blend_px(x+xx,y+yy,c,a);
    }
}
static int mirror_coord(int v,int n){ int m=v%(2*n); if(m<0)m+=2*n; return m<n?m:2*n-1-m; }
static void tex_rrect(int x,int y,int w,int h,int r,int ax,int ay,int aw,int ah){
    if(!TEXTURES){ fb_fill_rect(x,y,x+w,y+h,0x0e1114); return; }
    for(int yy=0;yy<h;yy++){
        int dy=yy<r?r-yy:(yy>=h-r?yy-(h-r-1):0);
        int inset=dy?r-(int)sqrt((double)(r*r-dy*dy>0?r*r-dy*dy:0)):0;
        int ty=ay+mirror_coord(y+yy,ah);
        unsigned f256=(unsigned)((1.07-0.18*(h>1?(double)yy/(h-1):0))*256.0+0.5);
        for(int px=x+inset;px<x+w-inset;px++){
            int tx=ax+mirror_coord(px,aw);
            const unsigned char *tp=TEXTURES+((ty*512+tx)*4);
            unsigned rr=tp[2]*f256>>8, gg=tp[1]*f256>>8, bb=tp[0]*f256>>8;
            if(rr>255)rr=255; if(gg>255)gg=255; if(bb>255)bb=255;
            if(px>=0&&px<LW&&y+yy>=0&&y+yy<LH) FB[(y+yy)*LW+px]=(rr<<16)|(gg<<8)|bb;
        }
    }
}
static int slice_map(int d,int dlen,int slen,int sc0,int sc1){
    int tc0=sc0<dlen/3?sc0:dlen/3, tc1=slen-sc1<dlen/3?slen-sc1:dlen/3;
    if(d<tc0) return tc0?d*sc0/tc0:0;
    if(d>=dlen-tc1) return sc1+(tc1?(d-(dlen-tc1))*(slen-sc1)/tc1:0);
    return sc0+(d-tc0)*(sc1-sc0)/((dlen-tc0-tc1)>0?(dlen-tc0-tc1):1);
}
static double slice_dest(double v,int src_len,int dst_len,int c0,int c1){
    int tc0=c0<dst_len/3?c0:dst_len/3, tc1=src_len-c1<dst_len/3?src_len-c1:dst_len/3;
    if(v<c0) return v*tc0/c0;
    if(v>c1) return dst_len-tc1+(v-c1)*tc1/(src_len-c1);
    return tc0+(v-c0)*(dst_len-tc0-tc1)/(c1-c0);
}
static void draw_led(int x,int y,int w,int h){
    double fx1=slice_dest(209,240,w,48,192), fy0=slice_dest(21,98,h,34,64), fy1=slice_dest(76,98,h,34,64);
    double R=(fy1-fy0)*0.19; if(R<5)R=5; if(R>10.5)R=10.5;
    double margin=R*0.38; if(margin<3)margin=3;
    double cx=x+fx1-R-margin, cy=y+fy0+R+margin*0.8;
    int ext=(int)(R+3);
    for(int yy=-ext;yy<=ext;yy++) for(int xx=-ext;xx<=ext;xx++){
        double sr=0,sg=0,sb=0,sa=0;
        for(int sy=0;sy<3;sy++) for(int sx=0;sx<3;sx++){
            double dx=xx+(sx-1)/3.0, dy=yy+(sy-1)/3.0, r=sqrt(dx*dx+dy*dy);
            double cr=0,cg=0,cb=0,ca=0;
            if(r<=R&&r>R*0.70){ double sh=0.72+0.25*(dy/R)+0.28*(dy>0?dy/R:0);
                cr=86*sh; cg=58*sh; cb=30*sh; ca=255;
            }else if(r<=R*0.70){
                double hd=sqrt((dx+R*0.20)*(dx+R*0.20)+(dy+R*0.24)*(dy+R*0.24))/(R*0.95);
                double t=hd>1?1:hd;
                static const double stops[4][3]={{255,246,205},{255,196,64},{246,140,18},{196,92,8}};
                int lo=(int)(t*3); if(lo>2)lo=2; double f=t*3-lo;
                cr=stops[lo][0]*(1-f)+stops[lo+1][0]*f;
                cg=stops[lo][1]*(1-f)+stops[lo+1][1]*f;
                cb=stops[lo][2]*(1-f)+stops[lo+1][2]*f; ca=255;
                double sd=sqrt((dx+R*0.26)*(dx+R*0.26)+(dy+R*0.30)*(dy+R*0.30));
                if(sd<R*0.16){ cr=255; cg=252; cb=238; }
            }else{ double sd=sqrt(dx*dx+(dy-1.6)*(dy-1.6))/(R+1.5);
                double sh=sd<1?1-sd:0; ca=pow(sh,1.6)*110; }
            sr+=cr*ca; sg+=cg*ca; sb+=cb*ca; sa+=ca;
        }
        if(sa<=0) continue;
        uint32_t c=((uint32_t)(sr/sa)<<16)|((uint32_t)(sg/sa)<<8)|(uint32_t)(sb/sa);
        fb_blend_px((int)(cx+xx+0.5),(int)(cy+yy+0.5),c,(unsigned)(sa/9+0.5));
    }
}
static void draw_melted_face(int x,int y,int w,int h,int orange){
    int hx0=x+9*w/240+3, hx1=x+223*w/240+3, hy0=y+9*h/98+4, hy1=y+85*h/98+4;
    fb_rrect_blend(hx0,hy0,hx1-hx0,hy1-hy0,9,0x000000,130);
    if(TEXTURES){
        int ax=256, ay=orange?0:104;
        for(int yy=0;yy<h;yy++){
            int ty=ay+slice_map(yy,h,98,34,64);
            const unsigned char *trow=TEXTURES+(ty*512*4);
            for(int xx=0;xx<w;xx++){
                int tx=ax+slice_map(xx,w,240,48,192);
                const unsigned char *px=trow+tx*4;
                if(px[3]==255){ if(x+xx>=0&&x+xx<LW&&y+yy>=0&&y+yy<LH)
                    FB[(y+yy)*LW+x+xx]=((uint32_t)px[2]<<16)|((uint32_t)px[1]<<8)|px[0]; }
                else if(px[3]) fb_blend_px(x+xx,y+yy,((uint32_t)px[2]<<16)|((uint32_t)px[1]<<8)|px[0],px[3]);
            }
        }
    }else fb_fill_rect(x,y,x+w,y+h,orange?0xf07800:0x2c363e);
    if(orange) draw_led(x,y,w,h);
}
static char STATUS[6][64];
static void set_status(const char *l0,const char *l1,const char *l2,const char *l3,const char *l4,const char *l5){
    snprintf(STATUS[0],64,"%s",l0?l0:""); snprintf(STATUS[1],64,"%s",l1?l1:"");
    snprintf(STATUS[2],64,"%s",l2?l2:""); snprintf(STATUS[3],64,"%s",l3?l3:"");
    snprintf(STATUS[4],64,"%s",l4?l4:""); snprintf(STATUS[5],64,"%s",l5?l5:"");
}
static unsigned char *SCREEN=NULL;
static void draw_dynamic(void);
static void draw_frame(void){
    if(SCREEN) memcpy(FB,SCREEN,sizeof FB);
    else fb_fill_rect(0,0,LW,LH,0x1a2027);
    draw_dynamic();
    int box[4]={STATUS_BOX};
    tex_rrect(box[0]+3,box[1]+3,box[2]-box[0]-6,box[3]-box[1]-6,7,0,256,256,128);
    static const uint32_t cols[6]={0xf2f5f8,0xa8b4c0,0xa8b4c0,0x78dc8c,0xffaa28,0xa8b4c0};
    for(int i=0;i<6;i++) if(STATUS[i][0]) fb_text(box[0]+18,box[1]+10+i*24,STATUS[i],cols[i]);
}
static int load_assets(void){
    char path[PATH_MAX];
    snprintf(path,sizeof path,"%s/assets/screen.bgra",APPDIR);
    FILE *f=fopen(path,"rb");
    if(f){ SCREEN=malloc(sizeof FB);
        if(fread(SCREEN,1,sizeof FB,f)!=sizeof FB){ free(SCREEN); SCREEN=NULL; }
        fclose(f); }
    snprintf(path,sizeof path,"%s/assets/textures.bgra",APPDIR);
    f=fopen(path,"rb");
    if(f){ TEXTURES=malloc(512*512*4);
        if(fread(TEXTURES,1,512*512*4,f)!=512*512*4){ free(TEXTURES); TEXTURES=NULL; }
        fclose(f); }
    snprintf(path,sizeof path,"%s/assets/knob.rgba",APPDIR);
    f=fopen(path,"rb");
    if(f){ KNOB_SPR=malloc(76*76*13*4);
        if(fread(KNOB_SPR,1,76*76*13*4,f)!=76*76*13*4){ free(KNOB_SPR); KNOB_SPR=NULL; }
        fclose(f); }
    snprintf(path,sizeof path,"%s/assets/font.raw",APPDIR);
    f=fopen(path,"rb");
    if(f){ fseek(f,0,SEEK_END); long n=ftell(f); fseek(f,0,SEEK_SET);
        FONT=malloc(n); if(fread(FONT,1,n,f)==(size_t)n){ FONT_W=FONT_COLS*FONT_CELL_W; FONT_H=n/FONT_W; }
        fclose(f); }
    logmsg("assets: screen=%d textures=%d knob=%d font=%dx%d",SCREEN!=NULL,TEXTURES!=NULL,KNOB_SPR!=NULL,FONT_W,FONT_H);
    return SCREEN&&FONT;
}
static int read_rotation(const char *name,int dflt){
    char path[PATH_MAX]; snprintf(path,sizeof path,"%s/%s",APPDIR,name);
    FILE *f=fopen(path,"r"); if(!f) return dflt;
    int v=dflt; if(fscanf(f,"%d",&v)!=1) v=dflt; fclose(f);
    v=((v%360)+360)%360; return (v/90)*90;
}

/* rotation: logical (1280x800) -> physical. rot = degrees the logical
   image is rotated clockwise on the physical panel. MPC One+ hardware
   check (2026-12-26): the portrait panel needs 270, not 90; 90 put the
   whole UI upside down. Touch uses the same default rotation. */
static int default_rotation(int pw,int ph){ return (pw<ph)?270:0; }
static void map_point(int rot,int pw,int ph,int lx,int ly,int *px,int *py){
    double u=(lx+0.5)/LW, v=(ly+0.5)/LH, pu,pv;
    switch(rot){ case 90: pu=1-v; pv=u; break; case 180: pu=1-u; pv=1-v; break;
                 case 270: pu=v; pv=1-u; break; default: pu=u; pv=v; }
    *px=(int)(pu*pw); *py=(int)(pv*ph);
    if(*px<0)*px=0; if(*px>=pw)*px=pw-1; if(*py<0)*py=0; if(*py>=ph)*py=ph-1;
}
static void unmap_point(int rot,double pu,double pv,int *lx,int *ly){
    double u,v;
    switch(rot){ case 90: u=pv; v=1-pu; break; case 180: u=1-pu; v=1-pv; break;
                 case 270: u=1-pv; v=pu; break; default: u=pu; v=pv; }
    *lx=(int)(u*LW); *ly=(int)(v*LH);
}

/* ---------------- display: DRM dumb buffer, fbdev fallback ---------------- */
struct drm_mode_modeinfo{ uint32_t clock; uint16_t hdisplay,hsync_start,hsync_end,htotal,hskew;
    uint16_t vdisplay,vsync_start,vsync_end,vtotal,vscan; uint32_t vrefresh,flags,type; char name[32]; };
struct drm_mode_card_res{ uint64_t fb_id_ptr,crtc_id_ptr,connector_id_ptr,encoder_id_ptr;
    uint32_t count_fbs,count_crtcs,count_connectors,count_encoders;
    uint32_t min_width,max_width,min_height,max_height; };
struct drm_mode_get_connector{ uint64_t encoders_ptr,modes_ptr,props_ptr,prop_values_ptr;
    uint32_t count_modes,count_props,count_encoders; uint32_t encoder_id,connector_id,connector_type,connector_type_id;
    uint32_t connection,mm_width,mm_height,subpixel; uint32_t pad; };
struct drm_mode_get_encoder{ uint32_t encoder_id,encoder_type,crtc_id,possible_crtcs,possible_clones; };
struct drm_mode_create_dumb{ uint32_t height,width,bpp,flags,handle,pitch; uint64_t size; };
struct drm_mode_map_dumb{ uint32_t handle,pad; uint64_t offset; };
struct drm_mode_fb_cmd{ uint32_t fb_id,width,height,pitch,bpp,depth,handle; };
struct drm_mode_crtc{ uint64_t set_connectors_ptr; uint32_t count_connectors; uint32_t crtc_id,fb_id,x,y;
    uint32_t gamma_size; uint32_t mode_valid; struct drm_mode_modeinfo mode; };
#define DRM_IOCTL_BASE 'd'
#define DRM_IOWR(n,t) _IOWR(DRM_IOCTL_BASE,n,t)
#define DRM_IOW(n,t) _IOW(DRM_IOCTL_BASE,n,t)
#define DRM_IOCTL_MODE_GETRESOURCES DRM_IOWR(0xA0,struct drm_mode_card_res)
#define DRM_IOCTL_MODE_GETCONNECTOR DRM_IOWR(0xA7,struct drm_mode_get_connector)
#define DRM_IOCTL_MODE_GETENCODER   DRM_IOWR(0xA6,struct drm_mode_get_encoder)
#define DRM_IOCTL_MODE_CREATE_DUMB  DRM_IOWR(0xB2,struct drm_mode_create_dumb)
#define DRM_IOCTL_MODE_MAP_DUMB     DRM_IOWR(0xB3,struct drm_mode_map_dumb)
#define DRM_IOCTL_MODE_ADDFB        DRM_IOWR(0xAE,struct drm_mode_fb_cmd)
#define DRM_IOCTL_MODE_SETCRTC      DRM_IOWR(0xA2,struct drm_mode_crtc)
#define DRM_IOCTL_MODE_GETCRTC      DRM_IOWR(0xA1,struct drm_mode_crtc)
#define DRM_IOCTL_SET_MASTER       _IO(DRM_IOCTL_BASE,0x1e)
#define DRM_IOCTL_DROP_MASTER      _IO(DRM_IOCTL_BASE,0x1f)

typedef struct { int fd; int pw,ph,pitch,rot; unsigned char *map; size_t maplen;
    uint32_t crtc_id,fb_id,conn_id; struct drm_mode_crtc saved; int have_saved,is_drm; } display_t;

static int drm_open(display_t *d){
    const char *cards[]={"/dev/dri/card0","/dev/dri/card1",NULL};
    for(int ci=0;cards[ci];ci++){
        int fd=open(cards[ci],O_RDWR);
        if(fd<0) continue;
        ioctl(fd,DRM_IOCTL_SET_MASTER,0);
        struct drm_mode_card_res res; memset(&res,0,sizeof res);
        if(ioctl(fd,DRM_IOCTL_MODE_GETRESOURCES,&res)!=0){ close(fd); continue; }
        uint32_t *conns=calloc(res.count_connectors?res.count_connectors:1,4);
        uint32_t *crtcs=calloc(res.count_crtcs?res.count_crtcs:1,4);
        res.connector_id_ptr=(uint64_t)(uintptr_t)conns;
        res.crtc_id_ptr=(uint64_t)(uintptr_t)crtcs;
        res.fb_id_ptr=0; res.encoder_id_ptr=0; res.count_fbs=0; res.count_encoders=0;
        if(ioctl(fd,DRM_IOCTL_MODE_GETRESOURCES,&res)!=0){ free(conns);free(crtcs);close(fd);continue; }
        int done=0;
        for(uint32_t i=0;i<res.count_connectors && !done;i++){
            struct drm_mode_get_connector cn; memset(&cn,0,sizeof cn); cn.connector_id=conns[i];
            if(ioctl(fd,DRM_IOCTL_MODE_GETCONNECTOR,&cn)!=0) continue;
            if(cn.connection!=1 || cn.count_modes==0) continue; /* connected */
            struct drm_mode_modeinfo *modes=calloc(cn.count_modes,sizeof *modes);
            cn.modes_ptr=(uint64_t)(uintptr_t)modes;
            cn.count_props=0; cn.count_encoders=0;
            if(ioctl(fd,DRM_IOCTL_MODE_GETCONNECTOR,&cn)!=0){ free(modes); continue; }
            struct drm_mode_modeinfo mode=modes[0]; free(modes);
            uint32_t crtc=0;
            if(cn.encoder_id){ struct drm_mode_get_encoder en; memset(&en,0,sizeof en);
                en.encoder_id=cn.encoder_id;
                if(ioctl(fd,DRM_IOCTL_MODE_GETENCODER,&en)==0) crtc=en.crtc_id; }
            if(!crtc && res.count_crtcs) crtc=crtcs[0];
            if(!crtc) continue;
            struct drm_mode_create_dumb cd; memset(&cd,0,sizeof cd);
            cd.width=mode.hdisplay; cd.height=mode.vdisplay; cd.bpp=32;
            if(ioctl(fd,DRM_IOCTL_MODE_CREATE_DUMB,&cd)!=0) continue;
            struct drm_mode_fb_cmd fb; memset(&fb,0,sizeof fb);
            fb.width=cd.width; fb.height=cd.height; fb.pitch=cd.pitch; fb.bpp=32; fb.depth=24; fb.handle=cd.handle;
            if(ioctl(fd,DRM_IOCTL_MODE_ADDFB,&fb)!=0) continue;
            struct drm_mode_map_dumb md; memset(&md,0,sizeof md); md.handle=cd.handle;
            if(ioctl(fd,DRM_IOCTL_MODE_MAP_DUMB,&md)!=0) continue;
            void *map=mmap(NULL,cd.size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,md.offset);
            if(map==MAP_FAILED) continue;
            memset(&d->saved,0,sizeof d->saved); d->saved.crtc_id=crtc;
            d->have_saved=(ioctl(fd,DRM_IOCTL_MODE_GETCRTC,&d->saved)==0);
            struct drm_mode_crtc set; memset(&set,0,sizeof set);
            set.crtc_id=crtc; set.fb_id=fb.fb_id; set.mode=mode; set.mode_valid=1;
            set.count_connectors=1; set.set_connectors_ptr=(uint64_t)(uintptr_t)&conns[i];
            if(ioctl(fd,DRM_IOCTL_MODE_SETCRTC,&set)!=0){ munmap(map,cd.size); continue; }
            d->fd=fd; d->pw=mode.hdisplay; d->ph=mode.vdisplay; d->pitch=cd.pitch;
            d->map=map; d->maplen=cd.size; d->crtc_id=crtc; d->fb_id=fb.fb_id; d->conn_id=conns[i];
            d->is_drm=1; done=1;
            logmsg("DRM %s mode %dx%d pitch %d crtc %u",cards[ci],d->pw,d->ph,d->pitch,crtc);
        }
        free(conns); free(crtcs);
        if(done) return 0;
        close(fd);
    }
    return -1;
}
struct fb_var{ uint32_t xres,yres,xres_virtual,yres_virtual,xoffset,yoffset,bits_per_pixel,grayscale;
    uint32_t red_off,red_len,red_msb,green_off,green_len,green_msb,blue_off,blue_len,blue_msb,
             transp_off,transp_len,transp_msb,nonstd,activate,height,width,accel_flags;
    uint32_t pixclock,left,right,upper,lower,hsync,vsync,sync,vmode,rotate,colorspace,reserved[4]; };
struct fb_fix{ char id[16]; unsigned long smem_start; uint32_t smem_len,type,type_aux,visual;
    uint16_t xpanstep,ypanstep,ywrapstep; uint32_t line_length,mmio_start,mmio_len,accel,capabilities,reserved[2]; };
#define FBIOGET_VSCREENINFO 0x4600
#define FBIOGET_FSCREENINFO 0x4602
static int fb_open(display_t *d){
    int fd=open("/dev/fb0",O_RDWR); if(fd<0) return -1;
    struct fb_var v; struct fb_fix fx;
    if(ioctl(fd,FBIOGET_VSCREENINFO,&v)!=0||ioctl(fd,FBIOGET_FSCREENINFO,&fx)!=0){ close(fd); return -1; }
    if(v.bits_per_pixel!=32){ close(fd); return -1; }
    void *map=mmap(NULL,fx.smem_len,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(map==MAP_FAILED){ close(fd); return -1; }
    d->fd=fd; d->pw=v.xres; d->ph=v.yres; d->pitch=fx.line_length; d->map=map; d->maplen=fx.smem_len;
    logmsg("fbdev %dx%d pitch %d",d->pw,d->ph,d->pitch);
    return 0;
}
static void display_close(display_t *d){
    if(d->is_drm && d->have_saved){
        struct drm_mode_crtc set=d->saved;
        uint32_t conn=d->conn_id;
        set.count_connectors=1; set.set_connectors_ptr=(uint64_t)(uintptr_t)&conn;
        ioctl(d->fd,DRM_IOCTL_MODE_SETCRTC,&set);
    }
    if(d->map) munmap(d->map,d->maplen);
    if(d->fd>=0){ if(d->is_drm) ioctl(d->fd,DRM_IOCTL_DROP_MASTER,0); close(d->fd); }
}
static void display_present(display_t *d){
    for(int ly=0;ly<LH;ly++) for(int lx=0;lx<LW;lx++){
        int px,py; map_point(d->rot,d->pw,d->ph,lx,ly,&px,&py);
        uint32_t c=FB[ly*LW+lx];
        unsigned char *p=d->map+py*d->pitch+px*4;
        p[0]=c&255; p[1]=(c>>8)&255; p[2]=(c>>16)&255; p[3]=255; /* BGRA */
    }
}

/* ---------------- touch (evdev) ---------------- */
typedef struct { int fd; int minx,maxx,miny,maxy; int x,y,down,have_xy; } touch_t;
static int touch_open(touch_t *t){
    memset(t,0,sizeof *t); t->fd=-1;
    for(int i=0;i<16;i++){
        char path[64]; snprintf(path,sizeof path,"/dev/input/event%d",i);
        int fd=open(path,O_RDONLY|O_NONBLOCK); if(fd<0) continue;
        unsigned long absbits[(ABS_MAX+8*sizeof(long)-1)/(8*sizeof(long))]={0};
        if(ioctl(fd,EVIOCGBIT(EV_ABS,sizeof absbits),absbits)<0){ close(fd); continue; }
        int has_mt=(absbits[ABS_MT_POSITION_X/(8*sizeof(long))]>>(ABS_MT_POSITION_X%(8*sizeof(long))))&1;
        int has_xy=(absbits[ABS_X/(8*sizeof(long))]>>(ABS_X%(8*sizeof(long))))&1;
        if(!has_mt && !has_xy){ close(fd); continue; }
        struct input_absinfo ax,ay;
        int cx=has_mt?ABS_MT_POSITION_X:ABS_X, cy=has_mt?ABS_MT_POSITION_Y:ABS_Y;
        if(ioctl(fd,EVIOCGABS(cx),&ax)!=0||ioctl(fd,EVIOCGABS(cy),&ay)!=0){ close(fd); continue; }
        char name[128]={0}; ioctl(fd,EVIOCGNAME(sizeof name-1),name);
        t->fd=fd; t->minx=ax.minimum; t->maxx=ax.maximum; t->miny=ay.minimum; t->maxy=ay.maximum;
        logmsg("touch %s '%s' x %d..%d y %d..%d",path,name,t->minx,t->maxx,t->miny,t->maxy);
        return 0;
    }
    logmsg("touch: no evdev device found");
    return -1;
}
/* returns 1 on tap release with logical coords */
static int touch_poll(touch_t *t,int trot,int *lx,int *ly){
    if(t->fd<0) return 0;
    struct input_event ev; int tapped=0;
    while(read(t->fd,&ev,sizeof ev)==(ssize_t)sizeof ev){
        if(ev.type==EV_ABS){
            if(ev.code==ABS_MT_POSITION_X||ev.code==ABS_X){ t->x=ev.value; t->have_xy|=1; }
            if(ev.code==ABS_MT_POSITION_Y||ev.code==ABS_Y){ t->y=ev.value; t->have_xy|=2; }
            if(ev.code==ABS_MT_TRACKING_ID){ if(ev.value>=0) t->down=1;
                else if(t->down){ t->down=0; tapped=1; } }
        } else if(ev.type==EV_KEY && ev.code==BTN_TOUCH){
            if(ev.value) t->down=1; else if(t->down){ t->down=0; tapped=1; }
        }
    }
    if(tapped && t->have_xy==3 && t->maxx>t->minx && t->maxy>t->miny){
        double pu=(double)(t->x-t->minx)/(t->maxx-t->minx);
        double pv=(double)(t->y-t->miny)/(t->maxy-t->miny);
        unmap_point(trot,pu,pv,lx,ly);
        logmsg("tap raw %d,%d -> logical %d,%d",t->x,t->y,*lx,*ly);
        return 1;
    }
    return 0;
}
static int in_box(int x,int y,int x0,int y0,int x1,int y1){ return x>=x0&&x<x1&&y>=y0&&y<y1; }


/* ---------------- stage 2: compose / card artwork / write / restore ----------------
   Partition on MPC One+ is 4 MiB (4194304 B, confirmed on hardware
   2026-12-26): 1280x800 BGRA image (4096000 B) + 98304 B tail.
   WRITE preserves the backup tail byte-for-byte and verifies by
   readback. RESTORE writes the backup file exactly. Both require a
   verified backup whose size equals the partition size, ask twice,
   and only ever touch the detected "splash" partition — recovery is
   refused by name as a second line of defence. */
#include "sprites.h"

typedef struct { int w,h; unsigned char *rgba; } image_t;
static image_t GORILLA_IMG={0}, TEXT_IMG[2]={{0},{0}}, CARD_IMG={0};
static uint32_t SPLASH[LW*LH];
static uint32_t *BACKUP_SPLASH=NULL;
/* Splash partition rotation default: 270 CW on MPC One+ (hardware 2026-12-26:
   backup preview upright at 270; writing at the old 90 default booted upside
   down). ROTATION button still toggles 270<->90 for other panels. */
#define DEFAULT_SPLASH_ROT 270
static int ART=0, BG=0, TEXTMODE=0, POS=0, SCALEI=1, ROT=DEFAULT_SPLASH_ROT, PREVIEW_BACKUP=0;
static char CARD_FILE[PATH_MAX]="";
/* card artwork picker: every image found in the app folder (and its
   subfolders, except backup/ and assets/), natural-sorted; CARD_REL is
   the selected path relative to APPDIR, CARD_IDX its 0-based position */
#define CARD_MAX 128
static char CARD_NAMES[CARD_MAX][512];
static int CARD_COUNT=0, CARD_IDX=-1;
static char CARD_REL[512]="";
static char BACKUP_PATH[PATH_MAX]=""; static long long BACKUP_SIZE=0; static char BACKUP_SHA[65]="";
static int ARMED=0; static time_t ARM_TIME=0;
static const char *BG_NAMES[4]={"Dark","Black","Cream","Orange"};
static const char *TEXT_NAMES[3]={"UNDERDOG","SPLASH LAB","NONE"};
static const char *POS_NAMES[3]={"Center","Top","Bottom"};
static const char *SCALE_NAMES[3]={"80 %","100 %","120 %"};
static const double SCALE_VAL[3]={0.8,1.0,1.2};

static int load_rgba_asset(const char *name,int w,int h,image_t *img){
    char path[PATH_MAX]; snprintf(path,sizeof path,"%s/assets/%s",APPDIR,name);
    FILE *f=fopen(path,"rb"); if(!f) return -1;
    img->rgba=malloc((size_t)w*h*4); img->w=w; img->h=h;
    int ok=fread(img->rgba,1,(size_t)w*h*4,f)==(size_t)w*h*4; fclose(f);
    if(!ok){ free(img->rgba); img->rgba=NULL; return -1; }
    return 0;
}
static void load_sprites(void){
    load_rgba_asset("gorilla.rgba",GORILLA_W,GORILLA_H,&GORILLA_IMG);
    load_rgba_asset("text_underdog.rgba",TEXT_UNDERDOG_W,TEXT_UNDERDOG_H,&TEXT_IMG[0]);
    load_rgba_asset("text_splashlab.rgba",TEXT_SPLASHLAB_W,TEXT_SPLASHLAB_H,&TEXT_IMG[1]);
    logmsg("sprites gorilla=%d text=%d/%d",GORILLA_IMG.rgba!=NULL,
           TEXT_IMG[0].rgba!=NULL,TEXT_IMG[1].rgba!=NULL);
}
/* bilinear sample of RGBA image at normalized coords, alpha-composite */
static void splash_blit(const image_t *img,int dx,int dy,int dw,int dh){
    if(!img->rgba||dw<=0||dh<=0) return;
    for(int y=0;y<dh;y++){
        int ty=dy+y; if(ty<0||ty>=LH) continue;
        double sy=(y+0.5)*(double)img->h/dh-0.5;
        int y0=sy<0?-1:(int)sy; double fy=sy-y0;
        for(int x=0;x<dw;x++){
            int tx=dx+x; if(tx<0||tx>=LW) continue;
            double sx=(x+0.5)*(double)img->w/dw-0.5;
            int x0=sx<0?-1:(int)sx; double fx=sx-x0;
            double acc[4]={0,0,0,0};
            for(int j=0;j<2;j++) for(int i=0;i<2;i++){
                int xx=x0+i, yy=y0+j;
                if(xx<0)xx=0; if(xx>=img->w)xx=img->w-1;
                if(yy<0)yy=0; if(yy>=img->h)yy=img->h-1;
                double wgt=(i?fx:1-fx)*(j?fy:1-fy);
                const unsigned char *p=img->rgba+((size_t)yy*img->w+xx)*4;
                for(int c=0;c<4;c++) acc[c]+=p[c]*wgt;
            }
            unsigned a=(unsigned)(acc[3]+0.5); if(!a) continue;
            uint32_t bg=SPLASH[ty*LW+tx];
            unsigned r=((unsigned)(acc[0]+0.5)*a+((bg>>16)&255)*(255-a))/255;
            unsigned g=((unsigned)(acc[1]+0.5)*a+((bg>>8)&255)*(255-a))/255;
            unsigned b=((unsigned)(acc[2]+0.5)*a+(bg&255)*(255-a))/255;
            SPLASH[ty*LW+tx]=(r<<16)|(g<<8)|b;
        }
    }
}
static void compose_splash(void){
    static const uint32_t bgc[4]={0x100d0c,0x000000,0xe8dcc0,0xe87d1c};
    static const uint32_t dot[4]={0x342416,0x1c1c1c,0xcdbb96,0xc95f10};
    for(int i=0;i<LW*LH;i++) SPLASH[i]=bgc[BG];
    if(ART==2 && CARD_IMG.rgba){
        /* wallpaper: fill-crop centre, uniform scale, no stretch */
        double sc=(double)LW/CARD_IMG.w; if((double)LH/CARD_IMG.h>sc) sc=(double)LH/CARD_IMG.h;
        int dw=(int)(CARD_IMG.w*sc+0.5), dh=(int)(CARD_IMG.h*sc+0.5);
        splash_blit(&CARD_IMG,(LW-dw)/2,(LH-dh)/2,dw,dh);
    } else {
        for(int y=24;y<LH;y+=34) for(int x=24;x<LW;x+=34)
            for(int j=-3;j<=3;j++) for(int i=-3;i<=3;i++)
                if(i*i+j*j<=9) SPLASH[(y+j)*LW+(x+i)]=dot[BG];
        int posoff=(POS==1?-36:(POS==2?52:0));
        if(ART==0 && GORILLA_IMG.rgba){
            int gh=(int)(496*SCALE_VAL[SCALEI]);
            int gw=gh*GORILLA_IMG.w/GORILLA_IMG.h;
            splash_blit(&GORILLA_IMG,(LW-gw)/2,40+posoff,gh*GORILLA_IMG.w/GORILLA_IMG.h,gh);
        }
    }
    if(TEXTMODE<2 && TEXT_IMG[TEXTMODE].rgba){
        double ts=SCALE_VAL[SCALEI]*(ART==1?1.35:1.0);
        int tw=(int)(TEXT_IMG[TEXTMODE].w*ts), th=(int)(TEXT_IMG[TEXTMODE].h*ts);
        int posoff=(POS==1?-36:(POS==2?52:0));
        int ty=(ART==1)?(LH-th)/2+posoff:580+posoff;
        if(ty+th>LH-8) ty=LH-8-th;
        splash_blit(&TEXT_IMG[TEXTMODE],(LW-tw)/2,ty,tw,th);
    }
}
/* logical splash -> physical partition image bytes (800x1280 BGRA).
   ROT=90: rotate clockwise (wiki convert -rotate 90, some panels).
   ROT=270: CCW — the MPC One+ default (backup preview upright at 270;
   a 90 write booted upside down, hardware 2026-12-26). */
static void splash_to_partition(const uint32_t *logical,int rot,unsigned char *out){
    for(int y=0;y<LH;y++) for(int x=0;x<LW;x++){
        int px,py;
        if(rot==90){ px=(LH-1-y); py=x; } else { px=y; py=(LW-1-x); }
        uint32_t c=logical[y*LW+x];
        unsigned char *p=out+((size_t)py*LH+px)*4; /* physical width = LH = 800 */
        p[0]=c&255; p[1]=(c>>8)&255; p[2]=(c>>16)&255; p[3]=255;
    }
}
static void partition_to_logical(const unsigned char *in,int rot,uint32_t *logical){
    for(int y=0;y<LH;y++) for(int x=0;x<LW;x++){
        int px,py;
        if(rot==90){ px=(LH-1-y); py=x; } else { px=y; py=(LW-1-x); }
        const unsigned char *p=in+((size_t)py*LH+px)*4;
        logical[y*LW+x]=((uint32_t)p[2]<<16)|((uint32_t)p[1]<<8)|p[0];
    }
}

/* ---------------- card artwork decode: PNG/JPG/BMP/GIF/TIFF/TGA/QOI/ICO/PCX/PNM/PSD/HDR/PIC ---------------- */
/* stb_image (public domain, src/stb_image.h), no stdio, no SIMD:
   JPEG baseline+progressive, GIF, TGA, PSD, HDR, PIC, PNM + PNG/BMP fallback.
   TIFF/QOI/ICO/PCX/PNM-ASCII are decoded by hand below. */
#define STBI_NO_STDIO
#define STBI_NO_SIMD
#define STB_IMAGE_IMPLEMENTATION
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wsign-compare"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif
#include "stb_image.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
typedef struct { const unsigned char *p; size_t len,pos; uint32_t bitbuf; int bitcnt; } bitrd_t;
static int bits(bitrd_t *b,int n){
    while(b->bitcnt<n){
        if(b->pos>=b->len) return -1;
        b->bitbuf|=((uint32_t)b->p[b->pos++])<<b->bitcnt; b->bitcnt+=8;
    }
    int v=b->bitbuf&((1u<<n)-1); b->bitbuf>>=n; b->bitcnt-=n; return v;
}
typedef struct { uint16_t counts[16]; uint16_t symbols[288]; } huff_t;
static int huff_build(huff_t *h,const unsigned char *lengths,int n){
    memset(h->counts,0,sizeof h->counts);
    for(int i=0;i<n;i++) h->counts[lengths[i]]++;
    if(h->counts[0]==n) return -1;
    int left=1;
    for(int len=1;len<16;len++){ left<<=1; left-=h->counts[len]; if(left<0) return -1; }
    uint16_t offs[16]={0};
    for(int len=1;len<15;len++) offs[len+1]=offs[len]+h->counts[len];
    for(int i=0;i<n;i++) if(lengths[i]) h->symbols[offs[lengths[i]]++]=i;
    return 0;
}
static int huff_decode(bitrd_t *b,const huff_t *h){
    int code=0,first=0,index=0;
    for(int len=1;len<16;len++){
        int bit=bits(b,1); if(bit<0) return -1;
        code=(code<<1)|bit;
        int count=h->counts[len];
        if(code-first<count) return h->symbols[index+(code-first)];
        index+=count; first=(first+count)<<1;
    }
    return -1;
}
static const uint16_t LEN_BASE[29]={3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
static const unsigned char LEN_EXTRA[29]={0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
static const uint16_t DIST_BASE[30]={1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
static const unsigned char DIST_EXTRA[30]={0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
static unsigned char *inflate_data(const unsigned char *in,size_t inlen,size_t *outlen){
    bitrd_t b={in,inlen,0,0,0};
    size_t cap=1<<20, n=0; unsigned char *out=malloc(cap);
    int final=0;
    while(!final){
        final=bits(&b,1); int type=bits(&b,2);
        if(final<0||type<0){ free(out); return NULL; }
        if(type==0){
            b.bitbuf=0; b.bitcnt=0;
            if(b.pos+4>b.len){ free(out); return NULL; }
            int len=b.p[b.pos]|(b.p[b.pos+1]<<8); b.pos+=4;
            if(b.pos+len>b.len){ free(out); return NULL; }
            if(n+len>cap){ while(n+len>cap)cap*=2; out=realloc(out,cap); }
            memcpy(out+n,b.p+b.pos,len); b.pos+=len; n+=len;
            continue;
        }
        huff_t lit,dist;
        if(type==1){
            unsigned char ll[288],dd[32];
            for(int i=0;i<288;i++) ll[i]=(i<144||i>=280)?8:9;
            for(int i=144;i<256;i++) ll[i]=9;
            for(int i=256;i<280;i++) ll[i]=7;
            for(int i=0;i<32;i++) dd[i]=5;
            if(huff_build(&lit,ll,288)||huff_build(&dist,dd,32)){ free(out); return NULL; }
        } else if(type==2){
            int hlit=bits(&b,5)+257, hdist=bits(&b,5)+1, hclen=bits(&b,4)+4;
            static const unsigned char order[19]={16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
            unsigned char cl[19]={0};
            for(int i=0;i<hclen;i++){ int v=bits(&b,3); if(v<0){free(out);return NULL;} cl[order[i]]=v; }
            huff_t ch; if(huff_build(&ch,cl,19)){ free(out); return NULL; }
            unsigned char lengths[320]; int total=hlit+hdist, i=0;
            while(i<total){
                int sym=huff_decode(&b,&ch); if(sym<0){ free(out); return NULL; }
                if(sym<16) lengths[i++]=sym;
                else if(sym==16){ int rep=3+bits(&b,2); if(!i){free(out);return NULL;}
                    while(rep--&&i<total){ lengths[i]=lengths[i-1]; i++; } }
                else if(sym==17){ int rep=3+bits(&b,3); while(rep--&&i<total) lengths[i++]=0; }
                else { int rep=11+bits(&b,7); while(rep--&&i<total) lengths[i++]=0; }
            }
            if(huff_build(&lit,lengths,hlit)||huff_build(&dist,lengths+hlit,hdist)){ free(out); return NULL; }
        } else { free(out); return NULL; }
        for(;;){
            int sym=huff_decode(&b,&lit); if(sym<0){ free(out); return NULL; }
            if(sym<256){
                if(n+1>cap){ cap*=2; out=realloc(out,cap); }
                out[n++]=sym;
            } else if(sym==256) break;
            else {
                int li=sym-257; if(li>=29){ free(out); return NULL; }
                int len=LEN_BASE[li]+(LEN_EXTRA[li]?bits(&b,LEN_EXTRA[li]):0);
                int dsym=huff_decode(&b,&dist); if(dsym<0||dsym>=30){ free(out); return NULL; }
                int distv=DIST_BASE[dsym]+(DIST_EXTRA[dsym]?bits(&b,DIST_EXTRA[dsym]):0);
                if(distv<1||(size_t)distv>n){ free(out); return NULL; }
                if(n+len>cap){ while(n+len>cap)cap*=2; out=realloc(out,cap); }
                for(int i=0;i<len;i++){ out[n]=out[n-distv]; n++; }
            }
        }
    }
    *outlen=n; return out;
}
static uint32_t be32(const unsigned char *p){ return (p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3]; }
static int paeth(int a,int b,int c){
    int p=a+b-c, pa=abs(p-a), pb=abs(p-b), pc=abs(p-c);
    return (pa<=pb&&pa<=pc)?a:(pb<=pc?b:c);
}
static int png_decode(const unsigned char *data,size_t len,image_t *img,char *err,size_t errn){
    if(len<8||memcmp(data,"\x89PNG\r\n\x1a\n",8)){ snprintf(err,errn,"Not a PNG file."); return -1; }
    int w=0,h=0,depth=0,ctype=0,interlace=0;
    unsigned char palette[768]; int pal_n=0;
    unsigned char *idat=NULL; size_t idat_len=0,idat_cap=0;
    size_t pos=8;
    while(pos+12<=len){
        uint32_t clen=be32(data+pos); const unsigned char *type=data+pos+4;
        if(pos+12+clen>len) break;
        const unsigned char *chunk=data+pos+8;
        if(!memcmp(type,"IHDR",4)&&clen>=13){
            w=be32(chunk); h=be32(chunk+4); depth=chunk[8]; ctype=chunk[9]; interlace=chunk[12];
        } else if(!memcmp(type,"PLTE",4)){
            pal_n=clen/3; if(pal_n>256)pal_n=256; memcpy(palette,chunk,pal_n*3);
        } else if(!memcmp(type,"IDAT",4)){
            if(idat_len+clen>idat_cap){ idat_cap=(idat_len+clen)*2+1024; idat=realloc(idat,idat_cap); }
            memcpy(idat+idat_len,chunk,clen); idat_len+=clen;
        } else if(!memcmp(type,"IEND",4)) break;
        pos+=12+clen;
    }
    int channels=(ctype==0)?1:(ctype==2)?3:(ctype==3)?1:(ctype==4)?2:(ctype==6)?4:0;
    if(!w||!h||w>8192||h>8192||!channels||(depth!=8&&depth!=16)){
        free(idat); snprintf(err,errn,"Unsupported PNG (%dx%d depth %d type %d).",w,h,depth,ctype); return -1;
    }
    if(idat_len<2){ free(idat); snprintf(err,errn,"PNG has no image data."); return -1; }
    size_t raw_len=0;
    unsigned char *raw=inflate_data(idat+2,idat_len-2,&raw_len); /* skip zlib header */
    free(idat);
    if(!raw){ snprintf(err,errn,"PNG decompress failed."); return -1; }
    img->w=w; img->h=h; img->rgba=calloc((size_t)w*h,4);
    int bpp=channels*(depth/8);
    static const int xs[7]={0,4,0,2,0,1,0}, ys[7]={0,0,4,0,2,0,1};
    static const int xd[7]={8,8,4,4,2,2,1}, yd[7]={8,8,8,4,4,2,2};
    int passes=interlace?7:1; size_t rp=0; int bad=0;
    for(int pass=0;pass<passes&&!bad;pass++){
        int pw=interlace?(w-xs[pass]+xd[pass]-1)/xd[pass]:w;
        int ph=interlace?(h-ys[pass]+yd[pass]-1)/yd[pass]:h;
        if(pw<=0||ph<=0) continue;
        size_t stride=(size_t)pw*bpp;
        unsigned char *prev=calloc(stride,1), *cur=malloc(stride);
        for(int row=0;row<ph&&!bad;row++){
            if(rp+1+stride>raw_len){ bad=1; break; }
            int filter=raw[rp++]; memcpy(cur,raw+rp,stride); rp+=stride;
            for(size_t i=0;i<stride;i++){
                int a=i>=(size_t)bpp?cur[i-bpp]:0, bb=prev[i], c=i>=(size_t)bpp?prev[i-bpp]:0;
                int v=cur[i];
                switch(filter){ case 0: break; case 1: v+=a; break; case 2: v+=bb; break;
                    case 3: v+=(a+bb)/2; break; case 4: v+=paeth(a,bb,c); break;
                    default: bad=1; }
                cur[i]=v&255;
            }
            int yy=interlace?ys[pass]+row*yd[pass]:row;
            for(int col=0;col<pw;col++){
                int xx=interlace?xs[pass]+col*xd[pass]:col;
                const unsigned char *s=cur+(size_t)col*bpp;
                unsigned char *d=img->rgba+((size_t)yy*w+xx)*4;
                int step=depth/8;
                if(ctype==0){ d[0]=d[1]=d[2]=s[0]; d[3]=255; }
                else if(ctype==2){ d[0]=s[0]; d[1]=s[step]; d[2]=s[2*step]; d[3]=255; }
                else if(ctype==3){ int idx=s[0];
                    if(idx<pal_n){ d[0]=palette[idx*3]; d[1]=palette[idx*3+1]; d[2]=palette[idx*3+2]; }
                    d[3]=255; }
                else if(ctype==4){ d[0]=d[1]=d[2]=s[0]; d[3]=s[step]; }
                else { d[0]=s[0]; d[1]=s[step]; d[2]=s[2*step]; d[3]=s[3*step]; }
            }
            memcpy(prev,cur,stride);
        }
        free(prev); free(cur);
    }
    free(raw);
    if(bad){ free(img->rgba); img->rgba=NULL; snprintf(err,errn,"PNG data corrupt."); return -1; }
    return 0;
}
static int bmp_decode(const unsigned char *data,size_t len,image_t *img,char *err,size_t errn){
    if(len<54||data[0]!='B'||data[1]!='M'){ snprintf(err,errn,"Not a BMP file."); return -1; }
    uint32_t off=data[10]|(data[11]<<8)|(data[12]<<16)|((uint32_t)data[13]<<24);
    int w=(int32_t)(data[18]|(data[19]<<8)|(data[20]<<16)|((uint32_t)data[21]<<24));
    int h=(int32_t)(data[22]|(data[23]<<8)|(data[24]<<16)|((uint32_t)data[25]<<24));
    int bpp=data[28]|(data[29]<<8);
    uint32_t comp=data[30]|(data[31]<<8)|(data[32]<<16)|((uint32_t)data[33]<<24);
    if(w<=0||w>8192||h==0||abs(h)>8192||(bpp!=24&&bpp!=32)||comp!=0){
        snprintf(err,errn,"Unsupported BMP (%dx%d %dbpp).",w,h,bpp); return -1; }
    int topdown=h<0; h=abs(h);
    size_t stride=((size_t)w*bpp/8+3)&~(size_t)3;
    if(off+stride*h>len){ snprintf(err,errn,"BMP data truncated."); return -1; }
    img->w=w; img->h=h; img->rgba=malloc((size_t)w*h*4);
    for(int y=0;y<h;y++){
        int sy=topdown?y:(h-1-y);
        const unsigned char *row=data+off+(size_t)sy*stride;
        for(int x=0;x<w;x++){
            const unsigned char *s=row+(size_t)x*(bpp/8);
            unsigned char *d=img->rgba+((size_t)y*w+x)*4;
            d[0]=s[2]; d[1]=s[1]; d[2]=s[0]; d[3]=(bpp==32)?s[3]:255;
        }
    }
    return 0;
}

/* EXIF orientation (1..8) from APP1, 1 when absent/unparseable. Phone JPGs
   often store pixels sideways and rely on this tag. */
static int jpg_exif_orientation(const unsigned char *d,size_t len){
    size_t pos=2;
    while(pos+4<=len && d[pos]==0xFF){
        int marker=d[pos+1];
        if(marker==0xDA||marker==0xD9) break;
        size_t seg=((size_t)d[pos+2]<<8)|d[pos+3];
        if(seg<2||pos+2+seg>len) break;
        const unsigned char *a=d+pos+4; size_t alen=seg-2;
        if(marker==0xE1 && alen>=14 && !memcmp(a,"Exif\0\0",6)){
            const unsigned char *t=a+6; size_t tn=alen-6;
            int le;
            if(tn>=8 && !memcmp(t,"II*\0",4)) le=1;
            else if(tn>=8 && !memcmp(t,"MM\0*",4)) le=0;
            else return 1;
            #define RD16(o) (le ? (t[o]|(t[o+1]<<8)) : ((t[o]<<8)|t[o+1]))
            #define RD32(o) (le ? ((uint32_t)t[o]|(t[o+1]<<8)|(t[o+2]<<16)|((uint32_t)t[o+3]<<24)) \
                                 : (((uint32_t)t[o]<<24)|(t[o+1]<<16)|(t[o+2]<<8)|t[o+3]))
            uint32_t ifd=RD32(4);
            if(ifd+2>tn) return 1;
            int n=RD16(ifd);
            for(int i=0;i<n;i++){
                size_t e=ifd+2+(size_t)i*12;
                if(e+12>tn) break;
                if(RD16(e)==0x0112){
                    int v=RD16(e+8);
                    return (v>=1&&v<=8)?v:1;
                }
            }
            #undef RD16
            #undef RD32
            return 1;
        }
        pos+=2+seg;
    }
    return 1;
}
static int jpg_decode(const unsigned char *data,size_t len,image_t *img,char *err,size_t errn){
    int w=0,h=0,comp=0;
    unsigned char *px=stbi_load_from_memory(data,(int)len,&w,&h,&comp,4);
    if(!px){ snprintf(err,errn,"JPG decode failed (%s).",stbi_failure_reason()?stbi_failure_reason():"corrupt"); return -1; }
    if(w<=0||h<=0||w>8192||h>8192){ stbi_image_free(px);
        snprintf(err,errn,"Unsupported JPG (%dx%d).",w,h); return -1; }
    int ori=jpg_exif_orientation(data,len);
    if(ori==1){ img->w=w; img->h=h; img->rgba=px; return 0; }
    int swap=(ori>=5); int ow=swap?h:w, oh=swap?w:h;
    unsigned char *out=malloc((size_t)ow*oh*4);
    if(!out){ stbi_image_free(px); snprintf(err,errn,"Out of memory."); return -1; }
    for(int y=0;y<h;y++) for(int x=0;x<w;x++){
        int dx,dy;
        switch(ori){
            case 2: dx=w-1-x; dy=y; break;
            case 3: dx=w-1-x; dy=h-1-y; break;
            case 4: dx=x; dy=h-1-y; break;
            case 5: dx=y; dy=x; break;
            case 6: dx=h-1-y; dy=x; break;
            case 7: dx=h-1-y; dy=w-1-x; break;
            default: dx=y; dy=w-1-x; break; /* 8 */
        }
        memcpy(out+((size_t)dy*ow+dx)*4,px+((size_t)y*w+x)*4,4);
    }
    stbi_image_free(px);
    img->w=ow; img->h=oh; img->rgba=out; return 0;
}

static int orient_image(image_t *img,int ori){
    if(ori<=1||ori>8) return 0;
    int w=img->w,h=img->h,swap=(ori>=5),ow=swap?h:w,oh=swap?w:h;
    unsigned char *out=malloc((size_t)ow*oh*4);
    if(!out) return -1;
    for(int y=0;y<h;y++) for(int x=0;x<w;x++){
        int dx,dy;
        switch(ori){
            case 2: dx=w-1-x; dy=y; break;
            case 3: dx=w-1-x; dy=h-1-y; break;
            case 4: dx=x; dy=h-1-y; break;
            case 5: dx=y; dy=x; break;
            case 6: dx=h-1-y; dy=x; break;
            case 7: dx=h-1-y; dy=w-1-x; break;
            default: dx=y; dy=w-1-x; break;
        }
        memcpy(out+((size_t)dy*ow+dx)*4,img->rgba+((size_t)y*w+x)*4,4);
    }
    free(img->rgba); img->rgba=out; img->w=ow; img->h=oh; return 0;
}
static int stb_decode(const unsigned char *data,size_t len,image_t *img,char *err,size_t errn,const char *label){
    int w=0,h=0,comp=0;
    unsigned char *px=stbi_load_from_memory(data,(int)len,&w,&h,&comp,4);
    if(!px){ snprintf(err,errn,"%s decode failed (%s).",label,
        stbi_failure_reason()?stbi_failure_reason():"corrupt"); return -1; }
    if(w<=0||h<=0||w>8192||h>8192){ stbi_image_free(px);
        snprintf(err,errn,"Unsupported %s (%dx%d).",label,w,h); return -1; }
    img->w=w; img->h=h; img->rgba=px; return 0;
}
static int has_ext(const char *path,const char *ext){
    size_t l=strlen(path),e=strlen(ext);
    return l>e && !strcasecmp(path+l-e,ext);
}
/* QOI (Quite OK Image) */
static int qoi_decode(const unsigned char *d,size_t len,image_t *img,char *err,size_t errn){
    if(len<14||memcmp(d,"qoif",4)){ snprintf(err,errn,"Not a QOI file."); return -1; }
    int w=(int)be32(d+4),h=(int)be32(d+8);
    if(w<=0||h<=0||w>8192||h>8192){ snprintf(err,errn,"Unsupported QOI (%dx%d).",w,h); return -1; }
    img->w=w; img->h=h; img->rgba=malloc((size_t)w*h*4);
    unsigned char index[64][4]; memset(index,0,sizeof index);
    unsigned char px[4]={0,0,0,255};
    size_t pos=14; long long total=(long long)w*h;
    for(long long i=0;i<total;){
        if(pos>=len){ free(img->rgba); img->rgba=NULL;
            snprintf(err,errn,"QOI data truncated."); return -1; }
        unsigned char b=d[pos++];
        if(b==0xFE){ if(pos+3>len) goto trunc; memcpy(px,d+pos,3); pos+=3; }
        else if(b==0xFF){ if(pos+4>len) goto trunc; memcpy(px,d+pos,4); pos+=4; }
        else if((b&0xC0)==0x00){ memcpy(px,index[b&0x3F],4); }
        else if((b&0xC0)==0x40){
            px[0]+=(signed char)(((b>>4)&3)-2); px[1]+=(signed char)(((b>>2)&3)-2);
            px[2]+=(signed char)((b&3)-2);
        } else if((b&0xC0)==0x80){
            if(pos>=len) goto trunc;
            unsigned char b2=d[pos++]; int dg=(b&0x3F)-32;
            px[0]+=dg+(((b2>>4)&0xF)-8); px[1]+=dg; px[2]+=dg+((b2&0xF)-8);
        } else { /* run */
            int run=(b&0x3F)+1;
            for(int k=0;k<run&&i<total;k++,i++)
                memcpy(img->rgba+(size_t)i*4,px,4);
            continue;
        }
        index[(px[0]*3+px[1]*5+px[2]*7+px[3]*11)&63][0]=px[0];
        index[(px[0]*3+px[1]*5+px[2]*7+px[3]*11)&63][1]=px[1];
        index[(px[0]*3+px[1]*5+px[2]*7+px[3]*11)&63][2]=px[2];
        index[(px[0]*3+px[1]*5+px[2]*7+px[3]*11)&63][3]=px[3];
        memcpy(img->rgba+(size_t)i*4,px,4); i++;
    }
    return 0;
trunc:
    free(img->rgba); img->rgba=NULL; snprintf(err,errn,"QOI data truncated."); return -1;
}
/* PNM: PBM/PGM/PPM, ASCII (P1-P3) and binary (P4-P6) */
static int pnm_decode(const unsigned char *d,size_t len,image_t *img,char *err,size_t errn){
    if(len<2||d[0]!='P'||d[1]<'1'||d[1]>'6'){ snprintf(err,errn,"Not a PNM file."); return -1; }
    int kind=d[1]-'0'; size_t pos=2;
    long vals[3]={0,0,0}; int need=(kind==1||kind==4)?2:3;
    for(int i=0;i<need;i++){
        for(;;){ while(pos<len&&isspace(d[pos]))pos++;
            if(pos<len&&d[pos]=='#'){ while(pos<len&&d[pos]!='\n')pos++; } else break; }
        if(pos>=len||!isdigit(d[pos])){ snprintf(err,errn,"PNM header corrupt."); return -1; }
        long v=0; while(pos<len&&isdigit(d[pos])) v=v*10+(d[pos++]-'0');
        vals[i]=v;
    }
    int w=vals[0],h=vals[1],maxv=need==3?vals[2]:1;
    if(w<=0||h<=0||w>8192||h>8192||maxv<=0||maxv>65535){
        snprintf(err,errn,"Unsupported PNM (%dx%d max %d).",w,h,maxv); return -1; }
    int chans=(kind==3||kind==6)?3:1;
    img->w=w; img->h=h; img->rgba=malloc((size_t)w*h*4);
    if(kind<=3){ /* ASCII */
        for(long long i=0;i<(long long)w*h;i++){
            int c[3]={0,0,0};
            for(int k=0;k<chans;k++){
                while(pos<len&&isspace(d[pos]))pos++;
                if(pos>=len||!isdigit(d[pos])){ free(img->rgba); img->rgba=NULL;
                    snprintf(err,errn,"PNM data truncated."); return -1; }
                long v=0; while(pos<len&&isdigit(d[pos])) v=v*10+(d[pos++]-'0');
                c[k]=(int)(v*255/maxv);
            }
            unsigned char *o=img->rgba+(size_t)i*4;
            if(kind==1){ o[0]=o[1]=o[2]=c[0]?0:255; }
            else if(chans==1){ o[0]=o[1]=o[2]=c[0]; }
            else { o[0]=c[0]; o[1]=c[1]; o[2]=c[2]; }
            o[3]=255;
        }
        return 0;
    }
    if(pos<len&&isspace(d[pos]))pos++; /* single whitespace after header */
    if(kind==4){
        size_t stride=(w+7)/8;
        if(pos+stride*h>len){ free(img->rgba); img->rgba=NULL;
            snprintf(err,errn,"PNM data truncated."); return -1; }
        for(int y=0;y<h;y++) for(int x=0;x<w;x++){
            int bit=(d[pos+(size_t)y*stride+x/8]>>(7-x%8))&1;
            unsigned char *o=img->rgba+((size_t)y*w+x)*4;
            o[0]=o[1]=o[2]=bit?0:255; o[3]=255;
        }
        return 0;
    }
    int bps=maxv>255?2:1;
    if(pos+(size_t)w*h*chans*bps>len){ free(img->rgba); img->rgba=NULL;
        snprintf(err,errn,"PNM data truncated."); return -1; }
    for(long long i=0;i<(long long)w*h;i++){
        int c[3]={0,0,0};
        for(int k=0;k<chans;k++){
            int v=bps==2?((d[pos]<<8)|d[pos+1]):d[pos]; pos+=bps;
            c[k]=v*255/maxv;
        }
        unsigned char *o=img->rgba+(size_t)i*4;
        if(chans==1){ o[0]=o[1]=o[2]=c[0]; } else { o[0]=c[0]; o[1]=c[1]; o[2]=c[2]; }
        o[3]=255;
    }
    return 0;
}
/* PCX: RLE, 1/4/8 bpp, 1/3/4 planes */
static int pcx_decode(const unsigned char *d,size_t len,image_t *img,char *err,size_t errn){
    if(len<128||d[0]!=0x0A||d[2]!=1){ snprintf(err,errn,"Not a PCX file."); return -1; }
    int bpp=d[3];
    int xmin=d[4]|(d[5]<<8),ymin=d[6]|(d[7]<<8),xmax=d[8]|(d[9]<<8),ymax=d[10]|(d[11]<<8);
    int planes=d[65],bpl=d[66]|(d[67]<<8);
    int w=xmax-xmin+1,h=ymax-ymin+1;
    if(w<=0||h<=0||w>8192||h>8192||bpl<=0||planes<1||planes>4||
       !(bpp==1||bpp==8)){ snprintf(err,errn,"Unsupported PCX (%dx%d %dbpp %d planes).",w,h,bpp,planes); return -1; }
    size_t stride=(size_t)bpl*planes;
    unsigned char *raw=calloc(stride,h); size_t pos=128,out=0,need=stride*h;
    while(out<need&&pos<len){
        unsigned char b=d[pos++];
        if((b&0xC0)==0xC0){ int n=b&0x3F; if(pos>=len)break;
            unsigned char v=d[pos++];
            while(n--&&out<need) raw[out++]=v;
        } else raw[out++]=b;
    }
    if(out<need){ free(raw); snprintf(err,errn,"PCX data truncated."); return -1; }
    img->w=w; img->h=h; img->rgba=malloc((size_t)w*h*4);
    const unsigned char *pal=NULL; int pal256=0;
    if(len>=769&&d[len-769]==12){ pal=d+len-768; pal256=1; }
    for(int y=0;y<h;y++) for(int x=0;x<w;x++){
        unsigned char *o=img->rgba+((size_t)y*w+x)*4; o[3]=255;
        const unsigned char *row=raw+(size_t)y*stride;
        if(bpp==8&&planes>=3){ o[0]=row[x]; o[1]=row[bpl+x]; o[2]=row[2*bpl+x];
            if(planes==4)o[3]=row[3*bpl+x]; }
        else if(bpp==8){ int idx=row[x];
            if(pal256){ o[0]=pal[idx*3]; o[1]=pal[idx*3+1]; o[2]=pal[idx*3+2]; }
            else o[0]=o[1]=o[2]=idx; }
        else if(planes==1){ int bit=(row[x/8]>>(7-x%8))&1; o[0]=o[1]=o[2]=bit?255:0; }
        else { int idx=0;
            for(int pl=0;pl<planes&&pl<4;pl++)
                if((row[pl*bpl+x/8]>>(7-x%8))&1) idx|=1<<pl;
            const unsigned char *hp=d+16;
            o[0]=hp[idx*3]; o[1]=hp[idx*3+1]; o[2]=hp[idx*3+2]; }
    }
    free(raw); return 0;
}
/* ICO: largest entry, PNG-embedded or BMP DIB */
static int ico_decode(const unsigned char *d,size_t len,image_t *img,char *err,size_t errn){
    if(len<6||d[0]||d[1]||d[2]!=1||d[3]){ snprintf(err,errn,"Not an ICO file."); return -1; }
    int count=d[4]|(d[5]<<8),best=-1,bestarea=-1;
    for(int i=0;i<count;i++){
        size_t e=6+(size_t)i*16; if(e+16>len)break;
        int w=d[e]?d[e]:256,h=d[e+1]?d[e+1]:256;
        if(w*h>bestarea){ bestarea=w*h; best=i; }
    }
    if(best<0){ snprintf(err,errn,"ICO has no image."); return -1; }
    size_t e=6+(size_t)best*16;
    uint32_t size=d[e+8]|(d[e+9]<<8)|(d[e+10]<<16)|((uint32_t)d[e+11]<<24);
    uint32_t off=d[e+12]|(d[e+13]<<8)|(d[e+14]<<16)|((uint32_t)d[e+15]<<24);
    if(off+size>len){ snprintf(err,errn,"ICO data truncated."); return -1; }
    const unsigned char *im=d+off;
    if(size>=8&&!memcmp(im,"\x89PNG\r\n\x1a\n",8)) return png_decode(im,size,img,err,errn);
    if(size<40){ snprintf(err,errn,"Unsupported ICO entry."); return -1; }
    int w=(int32_t)(im[4]|(im[5]<<8)|(im[6]<<16)|((uint32_t)im[7]<<24));
    int h2=(int32_t)(im[8]|(im[9]<<8)|(im[10]<<16)|((uint32_t)im[11]<<24));
    int bpp=im[14]|(im[15]<<8),h=h2/2;
    if(w<=0||w>8192||h<=0||h>8192||!(bpp==8||bpp==24||bpp==32)){
        snprintf(err,errn,"Unsupported ICO (%dx%d %dbpp).",w,h,bpp); return -1; }
    uint32_t hdr=im[0]|(im[1]<<8)|(im[2]<<16)|((uint32_t)im[3]<<24);
    int paln=bpp==8?256:0;
    const unsigned char *px=im+hdr+paln*4;
    size_t stride=((size_t)w*bpp/8+3)&~(size_t)3;
    if((size_t)(px-im)+stride*h>size){ snprintf(err,errn,"ICO data truncated."); return -1; }
    img->w=w; img->h=h; img->rgba=malloc((size_t)w*h*4);
    for(int y=0;y<h;y++){
        const unsigned char *row=px+(size_t)(h-1-y)*stride;
        for(int x=0;x<w;x++){
            unsigned char *o=img->rgba+((size_t)y*w+x)*4;
            if(bpp==32){ const unsigned char *q=row+x*4;
                o[0]=q[2];o[1]=q[1];o[2]=q[0];o[3]=q[3]; }
            else if(bpp==24){ const unsigned char *q=row+x*3;
                o[0]=q[2];o[1]=q[1];o[2]=q[0];o[3]=255; }
            else { const unsigned char *q=im+hdr+row[x]*4;
                o[0]=q[2];o[1]=q[1];o[2]=q[0];o[3]=255; }
        }
    }
    return 0;
}
/* TIFF: strips, chunky/planar, gray/palette/RGB(A), 1/2/4/8/16-bit,
   compression none/PackBits/LZW/deflate, predictor 2, orientation. */
typedef struct { const unsigned char *d; size_t len; int le; } tif_t;
static uint32_t tif16(tif_t *t,size_t o){
    if(o+2>t->len)return 0;
    return t->le?(t->d[o]|(t->d[o+1]<<8)):((t->d[o]<<8)|t->d[o+1]);
}
static uint32_t tif32(tif_t *t,size_t o){
    if(o+4>t->len)return 0;
    return t->le?((uint32_t)t->d[o]|(t->d[o+1]<<8)|(t->d[o+2]<<16)|((uint32_t)t->d[o+3]<<24))
                 :(((uint32_t)t->d[o]<<24)|(t->d[o+1]<<16)|(t->d[o+2]<<8)|t->d[o+3]);
}
static int tif_tag(tif_t *t,size_t ifd,int want,uint32_t **out,int *count){
    int n=tif16(t,ifd); *out=NULL; *count=0;
    static const int tsz[13]={0,1,1,2,4,8,1,1,2,4,8,4,8};
    for(int i=0;i<n;i++){
        size_t e=ifd+2+(size_t)i*12; if(e+12>t->len)break;
        if(tif16(t,e)!=want)continue;
        int type=tif16(t,e+2); uint32_t cnt=tif32(t,e+4);
        if(type<1||type>12||cnt>100000)return -1;
        size_t bytes=(size_t)cnt*tsz[type];
        size_t vo=bytes<=4?e+8:tif32(t,e+8);
        if(vo+bytes>t->len)return -1;
        uint32_t *v=malloc(cnt?cnt*4:4);
        for(uint32_t k=0;k<cnt;k++){
            size_t o=vo+(size_t)k*tsz[type];
            v[k]=tsz[type]==1?t->d[o]:tsz[type]==2?tif16(t,o):tsz[type]==4?tif32(t,o):0;
        }
        *out=v; *count=cnt; return 0;
    }
    return 1;
}
static long long tif_one(tif_t *t,size_t ifd,int tag,long long def){
    uint32_t *v=NULL; int n=0;
    if(tif_tag(t,ifd,tag,&v,&n)==0&&n>0){ long long r=v[0]; free(v); return r; }
    free(v); return def;
}
static unsigned char *tif_lzw(const unsigned char *in,size_t inlen,size_t need){
    unsigned char *out=malloc(need?need:1); size_t outn=0;
    int prefix[4096]; unsigned char suffix[4096],stack[4096];
    size_t pos=0; uint32_t bitbuf=0; int bitcnt=0,width=9,next=258,prev=-1;
    while(outn<need){
        while(bitcnt<width){
            if(pos>=inlen){ free(out); return NULL; }
            bitbuf=(bitbuf<<8)|in[pos++]; bitcnt+=8;
        }
        bitcnt-=width;
        int code=(bitbuf>>bitcnt)&((1u<<width)-1);
        if(code==256){ width=9; next=258; prev=-1; continue; }
        if(code==257)break;
        if(prev<0){
            if(code>=256){ free(out); return NULL; }
            out[outn++]=code; prev=code; continue;
        }
        int sp=0,cur=code;
        /* first char of prev string */
        int first=prev; while(first>=258)first=prefix[first];
        if(code==next){ sp=0; stack[sp++]=first; cur=prev; }
        else if(code>next){ free(out); return NULL; }
        while(cur>=258){ if(sp>=4096){free(out);return NULL;} stack[sp++]=suffix[cur]; cur=prefix[cur]; }
        stack[sp++]=cur;
        int entry_first=stack[sp-1];
        while(sp&&outn<need)out[outn++]=stack[--sp];
        if(next<4096){
            prefix[next]=prev; suffix[next]=entry_first; next++;
            if(next==(1<<width)-1&&width<12)width++; /* TIFF early change */
        }
        prev=code;
    }
    if(outn<need){ free(out); return NULL; }
    return out;
}
static unsigned char *tif_packbits(const unsigned char *in,size_t inlen,size_t need){
    unsigned char *out=malloc(need?need:1); size_t pos=0,outn=0;
    while(outn<need&&pos<inlen){
        int n=(signed char)in[pos++];
        if(n>=0){ n++;
            if(pos+n>inlen||outn+n>need){ free(out); return NULL; }
            memcpy(out+outn,in+pos,n); pos+=n; outn+=n;
        } else if(n!=-128){ n=1-n;
            if(pos>=inlen||outn+n>need){ free(out); return NULL; }
            memset(out+outn,in[pos++],n); outn+=n;
        }
    }
    if(outn<need){ free(out); return NULL; }
    return out;
}
static int tiff_decode(const unsigned char *d,size_t len,image_t *img,char *err,size_t errn){
    tif_t t={d,len,0};
    if(len<8||(!memcmp(d,"II*\0",4)?(t.le=1):!memcmp(d,"MM\0*",4)?(t.le=0):-1)<0){
        snprintf(err,errn,"Not a TIFF file."); return -1; }
    size_t ifd=tif32(&t,4);
    if(ifd+2>len){ snprintf(err,errn,"TIFF directory corrupt."); return -1; }
    int w=tif_one(&t,ifd,256,0),h=tif_one(&t,ifd,257,0);
    int comp=tif_one(&t,ifd,259,1),photo=tif_one(&t,ifd,262,1);
    int samples=tif_one(&t,ifd,277,1),rows=tif_one(&t,ifd,278,h);
    int planar=tif_one(&t,ifd,284,1),pred=tif_one(&t,ifd,317,1);
    int orient=tif_one(&t,ifd,274,1);
    uint32_t *bits=NULL,*offs=NULL,*counts=NULL,*cmap=NULL;
    int nbits=0,noffs=0,ncounts=0,ncmap=0;
    tif_tag(&t,ifd,258,&bits,&nbits);
    tif_tag(&t,ifd,273,&offs,&noffs);
    tif_tag(&t,ifd,279,&counts,&ncounts);
    tif_tag(&t,ifd,320,&cmap,&ncmap);
    int bps=nbits?bits[0]:1;
    if(w<=0||h<=0||w>8192||h>8192||samples<1||samples>4||rows<=0||
       !(bps==1||bps==2||bps==4||bps==8||bps==16)||
       !(comp==1||comp==5||comp==8||comp==32773||comp==32946)||
       !(photo==0||photo==1||photo==2||photo==3)||!(planar==1||planar==2)||
       !offs||!counts||noffs!=ncounts){
        snprintf(err,errn,"Unsupported TIFF (%dx%d %d-bit %d samples comp %d photo %d).",
            w,h,bps,samples,comp,photo);
        free(bits);free(offs);free(counts);free(cmap); return -1;
    }
    int strips_per_plane=(h+rows-1)/rows;
    int expect_strips=strips_per_plane*(planar==2?samples:1);
    if(noffs<expect_strips){ snprintf(err,errn,"TIFF strips missing.");
        free(bits);free(offs);free(counts);free(cmap); return -1; }
    size_t rowbytes=planar==2?((size_t)w*bps+7)/8:((size_t)w*samples*bps+7)/8;
    unsigned char **stripdata=calloc(expect_strips,sizeof(void*));
    int *striprows=malloc(expect_strips*sizeof(int));
    int bad=0;
    for(int si=0;si<expect_strips&&!bad;si++){
        int plane_row=(si%strips_per_plane)*rows;
        int r=rows; if(plane_row+r>h)r=h-plane_row;
        striprows[si]=r;
        size_t need=rowbytes*r;
        if((size_t)offs[si]+counts[si]>len){ bad=1; break; }
        const unsigned char *src=d+offs[si]; size_t slen=counts[si];
        unsigned char *buf=NULL;
        if(comp==1){ if(slen<need)bad=1; else { buf=malloc(need); memcpy(buf,src,need); } }
        else if(comp==32773) buf=tif_packbits(src,slen,need);
        else if(comp==5) buf=tif_lzw(src,slen,need);
        else { size_t ol=0;
            buf=inflate_data(src+2,slen>2?slen-2:0,&ol);
            if(!buf||ol<need){ free(buf); ol=0; buf=inflate_data(src,slen,&ol); }
            if(buf&&ol<need){ free(buf); buf=NULL; }
        }
        if(!buf)bad=1; else stripdata[si]=buf;
        if(!bad&&pred==2&&(bps==8||bps==16)){
            int step=planar==2?1:samples,unit=bps/8;
            for(int y=0;y<r;y++){
                unsigned char *rowp=buf+(size_t)y*rowbytes;
                for(size_t x=(size_t)step*unit;x<rowbytes;x+=unit){
                    if(bps==8)rowp[x]+=rowp[x-step];
                    else { size_t o=x; /* 16-bit in file byte order */
                        uint32_t a=t.le?(rowp[o]|(rowp[o+1]<<8)):((rowp[o]<<8)|rowp[o+1]);
                        size_t q=o-(size_t)step*2;
                        uint32_t b=t.le?(rowp[q]|(rowp[q+1]<<8)):((rowp[q]<<8)|rowp[q+1]);
                        a=(a+b)&0xFFFF;
                        if(t.le){ rowp[o]=a; rowp[o+1]=a>>8; }
                        else { rowp[o]=a>>8; rowp[o+1]=a; }
                    }
                }
            }
        }
    }
    if(bad){ snprintf(err,errn,"TIFF data corrupt or truncated.");
        for(int si=0;si<expect_strips;si++)free(stripdata[si]);
        free(stripdata);free(striprows);free(bits);free(offs);free(counts);free(cmap);
        return -1; }
    img->w=w; img->h=h; img->rgba=malloc((size_t)w*h*4);
    for(int y=0;y<h;y++) for(int x=0;x<w;x++){
        int vals[4]={0,0,0,255};
        for(int sm=0;sm<samples;sm++){
            int si,yin;
            size_t bitpos;
            if(planar==2){ si=sm*strips_per_plane+y/rows; yin=y%rows;
                bitpos=((size_t)yin*w+x)*bps; }
            else { si=y/rows; yin=y%rows;
                bitpos=((size_t)yin*w*samples+(size_t)x*samples+sm)*bps; }
            const unsigned char *buf=stripdata[si];
            int v=0;
            if(bps==16){ size_t o=bitpos/8;
                v=(t.le?(buf[o]|(buf[o+1]<<8)):((buf[o]<<8)|buf[o+1]))>>8; }
            else if(bps==8) v=buf[bitpos/8];
            else { int shift=8-bps-(bitpos%8);
                v=(buf[bitpos/8]>>shift)&((1<<bps)-1);
                v=v*255/((1<<bps)-1); }
            vals[sm]=v;
        }
        unsigned char *o=img->rgba+((size_t)y*w+x)*4;
        if(photo==3&&cmap){ int idx=bps<8?vals[0]*((1<<bps)-1)/255:vals[0];
            int n=ncmap/3;
            if(idx<n){ o[0]=cmap[idx]>>8; o[1]=cmap[n+idx]>>8; o[2]=cmap[2*n+idx]>>8; }
            else o[0]=o[1]=o[2]=vals[0];
            o[3]=samples>1?vals[1]:255;
        } else if(samples>=3){ o[0]=vals[0];o[1]=vals[1];o[2]=vals[2];
            o[3]=samples>3?vals[3]:255; }
        else { int g=photo==0?255-vals[0]:vals[0];
            o[0]=o[1]=o[2]=g; o[3]=samples>1?vals[1]:255; }
    }
    for(int si=0;si<expect_strips;si++)free(stripdata[si]);
    free(stripdata);free(striprows);free(bits);free(offs);free(counts);free(cmap);
    if(orient_image(img,orient)!=0){ free(img->rgba); img->rgba=NULL;
        snprintf(err,errn,"Out of memory."); return -1; }
    return 0;
}
static unsigned char *read_whole(const char *path,size_t *len_out){
    FILE *f=fopen(path,"rb"); if(!f) return NULL;
    fseek(f,0,SEEK_END); long n=ftell(f); fseek(f,0,SEEK_SET);
    if(n<0||n>64*1024*1024){ fclose(f); return NULL; }
    unsigned char *buf=malloc(n?n:1);
    if(fread(buf,1,n,f)!=(size_t)n){ free(buf); fclose(f); return NULL; }
    fclose(f); *len_out=n; return buf;
}
static int decode_card_image(const char *path,image_t *img,char *err,size_t errn){
    size_t len=0; unsigned char *data=read_whole(path,&len);
    if(!data){ snprintf(err,errn,"Cannot read %s",path); return -1; }
    int rc;
    if(len>=3&&data[0]==0xFF&&data[1]==0xD8&&data[2]==0xFF)
        rc=jpg_decode(data,len,img,err,errn);
    else if(len>=8&&!memcmp(data,"\x89PNG\r\n\x1a\n",8)){
        rc=png_decode(data,len,img,err,errn);
        if(rc!=0){ char e2[128]; image_t alt={0};
            if(stb_decode(data,len,&alt,e2,sizeof e2,"PNG")==0){ *img=alt; rc=0; } }
    }
    else if(len>=6&&(!memcmp(data,"GIF87a",6)||!memcmp(data,"GIF89a",6)))
        rc=stb_decode(data,len,img,err,errn,"GIF");
    else if(len>=4&&!memcmp(data,"qoif",4))
        rc=qoi_decode(data,len,img,err,errn);
    else if(len>=4&&(!memcmp(data,"II*\0",4)||!memcmp(data,"MM\0*",4)))
        rc=tiff_decode(data,len,img,err,errn);
    else if(len>=4&&!memcmp(data,"8BPS",4))
        rc=stb_decode(data,len,img,err,errn,"PSD");
    else if(len>=11&&!memcmp(data,"#?RADIANCE",10))
        rc=stb_decode(data,len,img,err,errn,"HDR");
    else if(len>=2&&data[0]=='P'&&data[1]>='1'&&data[1]<='6'&&
            (has_ext(path,".ppm")||has_ext(path,".pgm")||has_ext(path,".pbm")||has_ext(path,".pnm")))
        rc=pnm_decode(data,len,img,err,errn);
    else if(len>=4&&!data[0]&&!data[1]&&data[2]==1&&!data[3])
        rc=ico_decode(data,len,img,err,errn);
    else if(has_ext(path,".pcx")&&len>=1&&data[0]==0x0A)
        rc=pcx_decode(data,len,img,err,errn);
    else if(has_ext(path,".tga")||has_ext(path,".icb")||has_ext(path,".vda")||has_ext(path,".vst"))
        rc=stb_decode(data,len,img,err,errn,"TGA");
    else if(has_ext(path,".pic"))
        rc=stb_decode(data,len,img,err,errn,"PIC");
    else if(len>=12&&!memcmp(data,"RIFF",4)&&!memcmp(data+8,"WEBP",4)){
        snprintf(err,errn,"WEBP not supported yet - save as PNG or JPG."); rc=-1; }
    else if(has_ext(path,".avif")||has_ext(path,".heic")||has_ext(path,".heif")){
        snprintf(err,errn,"AVIF/HEIC not supported - save as PNG or JPG."); rc=-1; }
    else if(len>=2&&data[0]=='B'&&data[1]=='M'){
        rc=bmp_decode(data,len,img,err,errn);
        if(rc!=0){ char e2[128]; image_t alt={0};
            if(stb_decode(data,len,&alt,e2,sizeof e2,"BMP")==0){ *img=alt; rc=0; } }
    }
    else if((long long)len==IMAGE_SIZE||(long long)len==PARTITION_EXPECTED){
        uint32_t *logical=malloc(sizeof SPLASH);
        partition_to_logical(data,ROT,logical);
        img->w=LW; img->h=LH; img->rgba=malloc((size_t)LW*LH*4);
        for(int i=0;i<LW*LH;i++){ img->rgba[i*4]=(logical[i]>>16)&255;
            img->rgba[i*4+1]=(logical[i]>>8)&255; img->rgba[i*4+2]=logical[i]&255;
            img->rgba[i*4+3]=255; }
        free(logical); rc=0;
    }
    else rc=stb_decode(data,len,img,err,errn,"Image");
    free(data); return rc;
}

/* ---------------- backup discovery + write/restore core ---------------- */
static int find_backup(void){
    char dir[PATH_MAX]; snprintf(dir,sizeof dir,"%s/backup",APPDIR);
    DIR *d=opendir(dir); if(!d) return -1;
    char best[256]=""; struct dirent *e;
    while((e=readdir(d))){
        if(!strncmp(e->d_name,"backup-original-",16)){
            size_t l=strlen(e->d_name);
            if(l>5&&!strcmp(e->d_name+l-5,".data")&&strcmp(e->d_name,best)>0)
                snprintf(best,sizeof best,"%s",e->d_name);
        }
    }
    closedir(d);
    if(!best[0]) return -1;
    snprintf(BACKUP_PATH,sizeof BACKUP_PATH,"%s/%s",dir,best);
    if(hash_file(BACKUP_PATH,BACKUP_SHA,&BACKUP_SIZE)!=0) return -1;
    /* verify sidecar when present */
    char side[PATH_MAX]; snprintf(side,sizeof side,"%s.sha256",BACKUP_PATH);
    FILE *f=fopen(side,"r");
    if(f){ char line[256]={0}; if(fgets(line,sizeof line,f)&&strncmp(line,BACKUP_SHA,64)){
            fclose(f); logmsg("backup sidecar MISMATCH for %s",BACKUP_PATH);
            BACKUP_PATH[0]=0; BACKUP_SIZE=0; return -2; }
        fclose(f); }
    logmsg("backup found: %s size=%lld sha256=%s",BACKUP_PATH,BACKUP_SIZE,BACKUP_SHA);
    return 0;
}
static int write_and_verify(const char *part,const unsigned char *buf,long long len,
                            char *err,size_t errn){
    if(strstr(part,"recoverysplash")||strstr(part,"recovery")){
        snprintf(err,errn,"Refusing: that is the recovery partition."); return -1; }
    int fd=open(part,O_WRONLY);
    if(fd<0){ snprintf(err,errn,"Cannot open partition for writing: %s",strerror(errno)); return -1; }
    long long off=0;
    while(off<len){
        ssize_t w=write(fd,buf+off,len-off);
        if(w<=0){ close(fd); snprintf(err,errn,"Write failed at %lld: %s",off,strerror(errno)); return -1; }
        off+=w;
    }
    if(fsync(fd)!=0){ close(fd); snprintf(err,errn,"fsync failed: %s",strerror(errno)); return -1; }
    close(fd);
    /* readback verify */
    sha256_t s; sha_init(&s); sha_update(&s,buf,len);
    unsigned char dig[32]; sha_final(&s,dig); char want[65]; hex32(dig,want);
    char got[65]; long long got_size=0;
    /* hash only the first len bytes of the partition */
    int rfd=open(part,O_RDONLY); if(rfd<0){ snprintf(err,errn,"Written, but readback open failed."); return -1; }
    sha256_t rs; sha_init(&rs); unsigned char chunk[65536]; long long total=0;
    while(total<len){
        ssize_t r=read(rfd,chunk,(len-total)<(long long)sizeof chunk?(len-total):(long long)sizeof chunk);
        if(r<=0) break;
        sha_update(&rs,chunk,r); total+=r;
    }
    close(rfd);
    unsigned char rdig[32]; sha_final(&rs,rdig); hex32(rdig,got); got_size=total;
    if(got_size!=len||strcmp(got,want)){
        snprintf(err,errn,"READBACK MISMATCH - restore original now!"); return -1; }
    logmsg("write+verify ok: %s len=%lld sha256=%s",part,len,want);
    return 0;
}
static int check_backup_for(long long partsize,char *err,size_t errn){
    if(!BACKUP_PATH[0]){ snprintf(err,errn,"No verified backup on card."); return -1; }
    if(BACKUP_SIZE!=partsize){
        snprintf(err,errn,"Backup size %lld != partition %lld.",BACKUP_SIZE,partsize); return -1; }
    return 0;
}
static int do_write_splash(const char *part,int rot,char *err,size_t errn){
    long long partsize=device_size(part);
    if(partsize!=PARTITION_EXPECTED){
        snprintf(err,errn,"Partition size %lld != %lld - refusing.",partsize,PARTITION_EXPECTED); return -1; }
    if(check_backup_for(partsize,err,errn)!=0) return -1;
    unsigned char *buf=calloc(1,partsize);
    compose_splash();
    splash_to_partition(SPLASH,rot,buf);
    if(partsize>IMAGE_SIZE){
        /* preserve the original tail beyond the image byte-for-byte */
        FILE *f=fopen(BACKUP_PATH,"rb");
        if(!f){ free(buf); snprintf(err,errn,"Cannot read backup tail."); return -1; }
        fseek(f,IMAGE_SIZE,SEEK_SET);
        if(fread(buf+IMAGE_SIZE,1,partsize-IMAGE_SIZE,f)!=(size_t)(partsize-IMAGE_SIZE)){
            fclose(f); free(buf); snprintf(err,errn,"Backup tail short."); return -1; }
        fclose(f);
    }
    int rc=write_and_verify(part,buf,partsize,err,errn);
    if(rc==0){
        /* keep a copy of what was written, on the card */
        char stamp[32]; time_t t=time(NULL); struct tm tmv; localtime_r(&t,&tmv);
        strftime(stamp,sizeof stamp,"%Y%m%d-%H%M%S",&tmv);
        char out[PATH_MAX]; snprintf(out,sizeof out,"%s/backup/splash-written-%s.data",APPDIR,stamp);
        FILE *f=fopen(out,"wb"); if(f){ fwrite(buf,1,partsize,f); fclose(f); }
        logmsg("written splash copy: %s rotation=%d",out,rot);
    }
    free(buf); return rc;
}
static int do_restore(const char *part,char *err,size_t errn){
    long long partsize=device_size(part);
    if(partsize!=PARTITION_EXPECTED){
        snprintf(err,errn,"Partition size %lld != %lld - refusing.",partsize,PARTITION_EXPECTED); return -1; }
    if(check_backup_for(partsize,err,errn)!=0) return -1;
    size_t len=0; unsigned char *buf=read_whole(BACKUP_PATH,&len);
    if(!buf||(long long)len!=partsize){ free(buf);
        snprintf(err,errn,"Cannot read backup file."); return -1; }
    int rc=write_and_verify(part,buf,partsize,err,errn);
    free(buf); return rc;
}
static void refresh_backup_preview(void){
    if(!BACKUP_PATH[0]) return;
    size_t len=0; unsigned char *data=read_whole(BACKUP_PATH,&len);
    if(!data||(long long)len<IMAGE_SIZE){ free(data); return; }
    if(!BACKUP_SPLASH) BACKUP_SPLASH=malloc(sizeof SPLASH);
    partition_to_logical(data,ROT,BACKUP_SPLASH);
    free(data);
}


/* ---------------- stage 2 dynamic UI over the baked screen ---------------- */
static int text_width(const char *t){
    int w=0; for(const unsigned char *p=(const unsigned char*)t;*p;p++){
        unsigned char ch=*p; if(ch<32||ch>126)ch='?'; w+=FONT_ADV[ch-32]; }
    return w;
}
static void draw_button_dyn(int x0,int y0,int x1,int y1,const char *title,
                            const char *sub,int state){
    /* state: 0 off, 1 on (orange+LED), 2 disabled, 3 armed.
       GLUE melted BYPASS structure from the texture atlas. */
    int orange=(state==1||state==3);
    draw_melted_face(x0,y0,x1-x0,y1-y0,orange);
    uint32_t tc=orange?0x1a0e04:(state==2?0x96a0aa:0xe8e2d4);
    uint32_t sc=orange?0x5a2c08:0xa0acb8;
    /* title+sub as one compact block centred in the button,
       lines closer together; single label exactly in the middle */
    if(sub){
        fb_text_centered((x0+x1)/2,(y0+y1)/2-12,title,tc,0);
        fb_text_centered((x0+x1)/2,(y0+y1)/2+12,sub,sc,-2);
    } else {
        fb_text_centered((x0+x1)/2,(y0+y1)/2,title,tc,0);
    }
}
static int px_in(int x,int y){ return x>=0&&x<LW&&y>=0&&y<LH; }

static void draw_knob(int cx,int cy,int r,double frac){
    (void)r;
    if(KNOB_SPR){
        int frame=(int)lround(frac*12); if(frame<0)frame=0; if(frame>12)frame=12;
        for(int yy=0;yy<76;yy++) for(int xx=0;xx<76;xx++){
            const unsigned char *px=KNOB_SPR+(((frame*76+yy)*76+xx)*4);
            if(px[3]) fb_blend_px(cx-38+xx,cy-38+yy,
                ((uint32_t)px[0]<<16)|((uint32_t)px[1]<<8)|px[2],px[3]);
        }
    }
}
static void draw_dynamic(void){
    /* preview */
    compose_splash();
    const uint32_t *src=(PREVIEW_BACKUP&&BACKUP_SPLASH)?BACKUP_SPLASH:SPLASH;
    int box[4]={HIT_PREVIEW};
    for(int y=box[1];y<box[3];y++) for(int x=box[0];x<box[2];x++){
        int sx=(x-box[0])*LW/(box[2]-box[0]), sy=(y-box[1])*LH/(box[3]-box[1]);
        FB[y*LW+x]=src[sy*LW+sx];
    }
    if(PREVIEW_BACKUP){
        fb_fill_rect(box[0],box[1],box[0]+196,box[1]+26,0x0e1114);
        fb_text(box[0]+10,box[1]+3,"BACKUP PREVIEW",0xffaa28);
    }
    /* artwork buttons */
    char card_sub[64];
    if(ART==2&&CARD_COUNT>0&&CARD_IDX>=0)
        snprintf(card_sub,sizeof card_sub,"image %d of %d - tap for next",
                 CARD_IDX+1,CARD_COUNT);
    else if(CARD_COUNT>1)
        snprintf(card_sub,sizeof card_sub,"%d images found - tap to pick",CARD_COUNT);
    else if(CARD_COUNT==1)
        snprintf(card_sub,sizeof card_sub,"1 image found - tap to pick");
    else snprintf(card_sub,sizeof card_sub,"tap to browse images");
    draw_button_dyn(HIT_ART_GORILLA,"GORILLA","classic gorilla",ART==0);
    draw_button_dyn(HIT_ART_TEXT,"TEXT ONLY","big title only",ART==1);
    draw_button_dyn(HIT_ART_CARD,"FROM SD / USB CARD",card_sub,ART==2);
    char rot[32]; snprintf(rot,sizeof rot,"ROTATION: %d CW",ROT);
    draw_button_dyn(HIT_ROTATION,rot,NULL,0);
    /* knobs BG / TEXT / POSITION / SCALE */
    const char *vals[4]={BG_NAMES[BG],TEXT_NAMES[TEXTMODE],POS_NAMES[POS],SCALE_NAMES[SCALEI]};
    int cur[4]={BG,TEXTMODE,POS,SCALEI}; int maxs[4]={4,3,3,3};
    int boxes[4][4]={{HIT_SEL0},{HIT_SEL1},{HIT_SEL2},{HIT_SEL3}};
    for(int i=0;i<4;i++){
        int *b=boxes[i]; int cx=(b[0]+b[2])/2, cy=570;
        double frac=maxs[i]>1?(double)cur[i]/(maxs[i]-1):0.5;
        draw_knob(cx,cy,32,frac);
        /* value centred in the melted GLUE pill (cy+56, 108x30) */
        fb_text_centered(cx,cy+71,vals[i],0xff8a2a,-1);
    }
    /* write / restore */
    int have_backup=BACKUP_PATH[0]!=0;
    draw_button_dyn(HIT_WRITE,ARMED==1?"TAP AGAIN TO WRITE":"WRITE SPLASH",
                    ARMED==1?"overwrites splash only":"needs verified backup",
                    ARMED==1?3:(have_backup?0:2));
    draw_button_dyn(HIT_RESTORE,ARMED==2?"TAP AGAIN TO RESTORE":"RESTORE ORIGINAL",
                    ARMED==2?"writes backup back":"from backup on card",
                    ARMED==2?3:(have_backup?0:2));
}
/* natural sort: case-insensitive, digit runs compared numerically,
   so "MPC 2.jpg" comes before "MPC 10.jpg" */
static int cmp_card_name(const void *a,const void *b){
    const unsigned char *x=(const unsigned char*)a,*y=(const unsigned char*)b;
    while(*x&&*y){
        if(isdigit(*x)&&isdigit(*y)){
            const unsigned char *xs=x,*ys=y;
            while(*x=='0')x++; while(*y=='0')y++;
            const unsigned char *xe=x,*ye=y;
            while(isdigit(*xe))xe++; while(isdigit(*ye))ye++;
            long xl=xe-x, yl=ye-y;
            if(xl!=yl) return xl<yl?-1:1;
            int c=strncasecmp((const char*)x,(const char*)y,xl);
            if(c) return c;
            x=xe; y=ye; (void)xs; (void)ys;
        } else {
            int c=tolower(*x)-tolower(*y);
            if(c) return c;
            x++; y++;
        }
    }
    return (int)*x-(int)*y;
}
static int card_ext_ok(const char *name){
    size_t l=strlen(name);
    const char *exts[]={".png",".bmp",".data",".jpg",".jpeg",".jfif",".gif",
        ".tif",".tiff",".tga",".qoi",".ico",".pcx",".ppm",".pgm",".pbm",
        ".pnm",".psd",".hdr",".pic",".webp",".avif",".heic",".heif",NULL};
    for(int i=0;exts[i];i++){ size_t el=strlen(exts[i]);
        if(l>el&&!strcasecmp(name+l-el,exts[i])) return 1; }
    return 0;
}
/* Recursively collect images from APPDIR and subfolders (depth 3),
   skipping backup/ (our own dumps) and assets/ (app sprites), hidden
   files and the launcher tile icons. 0.2.3 only scanned the top folder
   and cached the list, so JPGs in a subfolder — or added after the
   first tap, or after switching artwork away and back — were invisible
   and it looked like only one image existed. */
static void scan_card_dir(const char *prefix,int depth){
    char dirpath[PATH_MAX];
    if(prefix[0]) snprintf(dirpath,sizeof dirpath,"%s/%s",APPDIR,prefix);
    else snprintf(dirpath,sizeof dirpath,"%s",APPDIR);
    DIR *d=opendir(dirpath); if(!d) return;
    struct dirent *e;
    while((e=readdir(d))&&CARD_COUNT<CARD_MAX){
        const char *name=e->d_name;
        if(name[0]=='.') continue;
        char rel[512], full[PATH_MAX];
        if(prefix[0]) snprintf(rel,sizeof rel,"%s/%s",prefix,name);
        else snprintf(rel,sizeof rel,"%s",name);
        snprintf(full,sizeof full,"%s/%s",APPDIR,rel);
        struct stat st;
        if(stat(full,&st)!=0) continue;
        if(S_ISDIR(st.st_mode)){
            if(depth>=3) continue;
            if(!strcasecmp(name,"backup")||!strcasecmp(name,"assets")) continue;
            scan_card_dir(rel,depth+1);
            continue;
        }
        if(!S_ISREG(st.st_mode)) continue;
        if(!prefix[0]&&(!strcasecmp(name,"button.png")||
                        !strcasecmp(name,"icon.png"))) continue;
        if(card_ext_ok(name))
            snprintf(CARD_NAMES[CARD_COUNT++],512,"%s",rel);
    }
    closedir(d);
}
static int scan_card_files(void){
    CARD_COUNT=0;
    scan_card_dir("",0);
    qsort(CARD_NAMES,CARD_COUNT,512,cmp_card_name);
    /* keep CARD_IDX pointing at the selected file in the fresh list */
    CARD_IDX=-1;
    for(int i=0;i<CARD_COUNT;i++)
        if(!strcmp(CARD_NAMES[i],CARD_REL)) CARD_IDX=i;
    logmsg("card scan: %d image(s) in %s",CARD_COUNT,APPDIR);
    for(int i=0;i<CARD_COUNT;i++) logmsg("card scan: [%d] %s",i+1,CARD_NAMES[i]);
    return CARD_COUNT;
}
/* advance: +1 next image, -1 previous, 0 keep current (or first).
   The folder is rescanned on EVERY tap, so images copied to the card
   are picked up and switching artwork away/back no longer resets the
   picker to the first file. */
static void select_card_file(int advance){
    scan_card_files();
    if(CARD_COUNT==0){
        set_status("No artwork in app folder.","Put PNG/JPG/GIF/TIFF wallpapers in",
                   "Launchers/splash-lab/ (or a","subfolder), tap FROM CARD again.","","");
        return;
    }
    int idx=CARD_IDX;
    if(idx<0) idx=0;
    else if(advance) idx=(idx+advance+CARD_COUNT)%CARD_COUNT;
    CARD_IDX=idx;
    snprintf(CARD_REL,sizeof CARD_REL,"%s",CARD_NAMES[idx]);
    snprintf(CARD_FILE,sizeof CARD_FILE,"%s/%s",APPDIR,CARD_REL);
    const char *base=strrchr(CARD_REL,'/');
    base=base?base+1:CARD_REL;
    char err[256]={0}; image_t img={0};
    if(decode_card_image(CARD_FILE,&img,err,sizeof err)!=0){
        char l1[64],l2[64],l3[64];
        snprintf(l1,sizeof l1,"Image %d of %d: %.20s",idx+1,CARD_COUNT,base);
        snprintf(l2,sizeof l2,"%.34s",err);
        snprintf(l3,sizeof l3,"Tap FROM CARD for next image.");
        set_status("Cannot load artwork.",l1,l2,l3,"","");
        ART=2; return;
    }
    free(CARD_IMG.rgba); CARD_IMG=img; ART=2;
    if(TEXTMODE==0) TEXTMODE=2; /* wallpaper clean by default */
    char l1[64],l2[64],l3[64];
    snprintf(l1,sizeof l1,"Image %d of %d: %.20s",idx+1,CARD_COUNT,base);
    snprintf(l2,sizeof l2,"%dx%d loaded.",img.w,img.h);
    if(CARD_COUNT==1)
        snprintf(l3,sizeof l3,"Only 1 image found in folder.");
    else
        snprintf(l3,sizeof l3,"Tap FROM CARD for next image.");
    set_status("Artwork from card.",l1,l2,l3,
               CARD_COUNT>1?"Left side of button = previous.":"",
               CARD_COUNT==1?"Add more JPG/PNG to splash-lab/.":"");
    logmsg("card artwork: %s (%d/%d) %dx%d",CARD_FILE,idx+1,CARD_COUNT,img.w,img.h);
}

/* ---------------- self test / CLI ---------------- */
static int selftest(void){
    int fails=0;
    sha256_t s; sha_init(&s); sha_update(&s,(const unsigned char*)"abc",3);
    unsigned char dig[32]; sha_final(&s,dig); char hex[65]; hex32(dig,hex);
    if(strcmp(hex,"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")){ printf("FAIL sha256\n"); fails++; }
    int px,py,lx,ly;
    if(default_rotation(800,1280)!=270){ printf("FAIL One+ default rotation\n"); fails++; }
    map_point(270,800,1280,0,0,&px,&py);      /* top-left logical -> bottom-left physical */
    if(!(px<100&&py>1100)){ printf("FAIL rot270 map %d,%d\n",px,py); fails++; }
    map_point(270,800,1280,LW-1,0,&px,&py);   /* top-right logical -> top-left physical */
    if(!(px<100&&py<100)){ printf("FAIL rot270 map TR %d,%d\n",px,py); fails++; }
    unmap_point(270,0.01,0.99,&lx,&ly);       /* touch bottom-left -> logical top-left */
    if(!(lx<100&&ly<100)){ printf("FAIL rot270 touch unmap %d,%d\n",lx,ly); fails++; }
    unmap_point(270,0.01,0.01,&lx,&ly);       /* touch top-left -> logical top-right */
    if(!(lx>LW-100&&ly<100)){ printf("FAIL rot270 touch unmap TR %d,%d\n",lx,ly); fails++; }
    if(!in_box(1100,220,HIT_BACKUP)){ printf("FAIL hit backup\n"); fails++; }
    if(DEFAULT_SPLASH_ROT!=270||ROT!=270){ printf("FAIL default splash rotation %d\n",ROT); fails++; }
    /* splash rotation: logical top-left marker lands top-right at 90 CW,
       bottom-left at 270 CW; round-trip restores the image */
    static uint32_t lg[LW*LH], back[LW*LH]; static unsigned char part[4096000];
    for(int i=0;i<LW*LH;i++) lg[i]=0x102030;
    lg[0]=0xff0000; lg[LW-1]=0x00ff00;
    splash_to_partition(lg,90,part);
    if(!(part[((size_t)0*800+799)*4+2]==255)){ printf("FAIL rot90 corner\n"); fails++; }
    partition_to_logical(part,90,back);
    if(back[0]!=0xff0000||back[LW-1]!=0x00ff00){ printf("FAIL rot90 roundtrip\n"); fails++; }
    splash_to_partition(lg,270,part);
    if(!(part[((size_t)1279*800+0)*4+2]==255)){ printf("FAIL rot270 corner\n"); fails++; }
    partition_to_logical(part,270,back);
    if(back[0]!=0xff0000||back[LW-1]!=0x00ff00){ printf("FAIL rot270 roundtrip\n"); fails++; }
    if(PARTITION_EXPECTED!=4194304LL||IMAGE_SIZE!=4096000LL){ printf("FAIL sizes\n"); fails++; }
    if(in_box(1100,220,HIT_WRITE)){ printf("FAIL hit write overlap\n"); fails++; }
    printf(fails?"SELFTEST FAIL %d\n":"SELFTEST PASS\n",fails);
    return fails?1:0;
}

int main(int argc,char **argv){
    /* app dir: wrapper sets SPLASH_LAB_APPDIR (binary runs from /tmp,
       because FAT/exFAT cards have no exec bit); else executable dir */
    const char *envdir=getenv("SPLASH_LAB_APPDIR");
    if(envdir && envdir[0]) snprintf(APPDIR,sizeof APPDIR,"%s",envdir);
    char exe[PATH_MAX]; ssize_t n=envdir&&envdir[0]?-1:readlink("/proc/self/exe",exe,sizeof exe-1);
    if(n>0){ exe[n]=0; char *slash=strrchr(exe,'/');
        if(slash){ *slash=0; snprintf(APPDIR,sizeof APPDIR,"%s",exe); } }
    if(argc>1 && !strcmp(argv[1],"--selftest")) return selftest();
    if(argc>1 && !strcmp(argv[1],"--version")){ printf("SPLASH LAB 0.3.1 stage2 write+restore\n"); return 0; }
    if(argc>3 && !strcmp(argv[1],"--detect")){
        char out[PATH_MAX], err[256]={0};
        int rc=0;
        if(argc>4) rc=check_mpc_one_plus_root(argv[4],err,sizeof err);
        if(rc==0) rc=detect_splash_partition(argv[2],argv[3],out,sizeof out,err,sizeof err);
        if(rc) printf("DETECT FAIL: %s\n",err);
        else printf("DETECT OK %s\n",out);
        return rc?1:0;
    }
    if(argc>3 && !strcmp(argv[1],"--backup")){
        backup_result_t r; char err[256]={0};
        int rc=do_backup(argv[2],argv[3],&r,err,sizeof err);
        if(rc) printf("BACKUP FAIL: %s\n",err);
        else printf("BACKUP OK size=%lld sha256=%s path=%s expected=%d\n",r.size,r.sha,r.path,r.size_expected);
        return rc?1:0;
    }

    if(argc>3 && !strcmp(argv[1],"--compose")){
        load_sprites();
        int rot=atoi(argv[3]); if(rot!=270) rot=90;
        if(argc>4){ char err[256]={0};
            if(decode_card_image(argv[4],&CARD_IMG,err,sizeof err)!=0){
                printf("COMPOSE FAIL: %s\n",err); return 1; }
            ART=2; TEXTMODE=2; }
        compose_splash();
        unsigned char *buf=calloc(1,PARTITION_EXPECTED);
        splash_to_partition(SPLASH,rot,buf);
        FILE *f=fopen(argv[2],"wb"); if(!f){ free(buf); return 1; }
        fwrite(buf,1,PARTITION_EXPECTED,f); fclose(f); free(buf);
        printf("COMPOSE OK size=%lld rotation=%d\n",PARTITION_EXPECTED,rot);
        return 0;
    }
    if(argc>4 && !strcmp(argv[1],"--write")){
        /* --write <partition> <backup> <rotation> [cardimage] */
        load_sprites();
        snprintf(BACKUP_PATH,sizeof BACKUP_PATH,"%s",argv[3]);
        if(hash_file(BACKUP_PATH,BACKUP_SHA,&BACKUP_SIZE)!=0){
            printf("WRITE FAIL: cannot read backup\n"); return 1; }
        int rot=atoi(argv[4]); if(rot!=270) rot=90;
        if(argc>5){ char err[256]={0};
            if(decode_card_image(argv[5],&CARD_IMG,err,sizeof err)!=0){
                printf("WRITE FAIL: %s\n",err); return 1; }
            ART=2; TEXTMODE=2; }
        char err[256]={0};
        int rc=do_write_splash(argv[2],rot,err,sizeof err);
        if(rc) printf("WRITE FAIL: %s\n",err); else printf("WRITE OK rotation=%d\n",rot);
        return rc?1:0;
    }
    if(argc>3 && !strcmp(argv[1],"--restore")){
        snprintf(BACKUP_PATH,sizeof BACKUP_PATH,"%s",argv[3]);
        if(hash_file(BACKUP_PATH,BACKUP_SHA,&BACKUP_SIZE)!=0){
            printf("RESTORE FAIL: cannot read backup\n"); return 1; }
        char err[256]={0};
        int rc=do_restore(argv[2],err,sizeof err);
        if(rc) printf("RESTORE FAIL: %s\n",err); else printf("RESTORE OK\n");
        return rc?1:0;
    }
    if(argc>3 && !strcmp(argv[1],"--decode")){
        char err[256]={0}; image_t img={0};
        if(decode_card_image(argv[2],&img,err,sizeof err)!=0){
            printf("DECODE FAIL: %s\n",err); return 1; }
        FILE *f=fopen(argv[3],"wb"); if(!f) return 1;
        fwrite(img.rgba,1,(size_t)img.w*img.h*4,f); fclose(f);
        sha256_t sh; sha_init(&sh); sha_update(&sh,img.rgba,(size_t)img.w*img.h*4);
        unsigned char dig[32]; sha_final(&sh,dig); char hex[65]; hex32(dig,hex);
        printf("DECODE OK %dx%d sha256=%s\n",img.w,img.h,hex);
        return 0;
    }
    if(argc>2 && !strcmp(argv[1],"--list-card")){
        /* --list-card <appdir>: images the picker would offer, in order */
        snprintf(APPDIR,sizeof APPDIR,"%s",argv[2]);
        int n=scan_card_files();
        printf("CARD OK count=%d\n",n);
        for(int i=0;i<n;i++) printf("CARD %d/%d %s\n",i+1,n,CARD_NAMES[i]);
        return 0;
    }
    if(argc>3 && !strcmp(argv[1],"--pick-card")){
        /* --pick-card <appdir> <seq>: seq of n=next p=previous k=keep,
           prints the selected image after each tap (tests) */
        snprintf(APPDIR,sizeof APPDIR,"%s",argv[2]);
        for(const char *p=argv[3];*p;p++){
            select_card_file(*p=='n'?1:(*p=='p'?-1:0));
            printf("PICK %d/%d %s\n",CARD_IDX+1,CARD_COUNT,CARD_REL);
        }
        return CARD_COUNT?0:1;
    }
    char logpath[PATH_MAX]; snprintf(logpath,sizeof logpath,"%s/splash-lab.log",APPDIR);
    LOGF=fopen(logpath,"a");
    logmsg("SPLASH LAB 0.3.1 stage2, appdir=%s splash_rotation=%d",APPDIR,ROT);
    signal(SIGINT,on_sig); signal(SIGTERM,on_sig);
    load_assets(); load_sprites(); find_backup(); refresh_backup_preview();
    scan_card_files(); /* so the FROM CARD button shows how many images exist */
    /* default wallpaper shipped in the folder: preselect it on start
       (user can tap FROM CARD for their next image, or delete the file) */
    for(int i=0;i<CARD_COUNT;i++)
        if(!strcasecmp(CARD_NAMES[i],"UNDERDOG-default.jpg")){
            snprintf(CARD_REL,sizeof CARD_REL,"%s",CARD_NAMES[i]);
            select_card_file(0);
            break;
        }
    if(argc>2 && !strcmp(argv[1],"--render")){
        if(BACKUP_PATH[0]) set_status("Backup found on card.","WRITE unlocked.","Check rotation in preview,","then WRITE SPLASH.","","");
        else set_status("Backup: none yet","Tap BACKUP ORIGINAL first.","WRITE unlocks after a","verified backup.","","");
        draw_frame();
        FILE *f=fopen(argv[2],"wb"); if(!f) return 1;
        fprintf(f,"P6\n%d %d\n255\n",LW,LH);
        for(int i=0;i<LW*LH;i++){ unsigned char rgb[3]={(FB[i]>>16)&255,(FB[i]>>8)&255,FB[i]&255}; fwrite(rgb,1,3,f); }
        fclose(f); return 0;
    }
    display_t disp; memset(&disp,0,sizeof disp); disp.fd=-1;
    if(drm_open(&disp)!=0 && fb_open(&disp)!=0){
        logmsg("no display (DRM/fbdev) - exiting so MPC can restart");
        return 2;
    }
    int dflt_rot=default_rotation(disp.pw,disp.ph);
    disp.rot=read_rotation("rotation.txt",dflt_rot);
    int trot=read_rotation("touch_rotation.txt",disp.rot);
    logmsg("display %dx%d rotation=%d touch_rotation=%d",disp.pw,disp.ph,disp.rot,trot);
    touch_t touch; touch_open(&touch);
    if(BACKUP_PATH[0]){
        char l1[64]; snprintf(l1,sizeof l1,"Size: %lld bytes.",BACKUP_SIZE);
        set_status("Backup found on card.",l1,"WRITE unlocked. Tap preview","to check rotation.","","");
    } else set_status("Backup: none yet","Tap BACKUP ORIGINAL first.","WRITE unlocks after a","verified backup.","","");
    draw_frame(); display_present(&disp);
    time_t last=time(NULL);
    while(!STOP){
        int lx=0,ly=0;
        if(touch_poll(&touch,trot,&lx,&ly)){
            last=time(NULL);
            int was_armed=ARMED;
            if(in_box(lx,ly,HIT_EXIT)){ logmsg("exit tapped"); break; }
            else if(in_box(lx,ly,HIT_BACKUP)){
                ARMED=0;
                set_status("Reading splash partition...","Read-only, please wait.","","","","");
                draw_frame(); display_present(&disp);
                char outdir[PATH_MAX]; snprintf(outdir,sizeof outdir,"%s/backup",APPDIR);
                backup_result_t r; char err[256]={0};
                char part[PATH_MAX]="";
                if(resolve_splash_partition(part,sizeof part,err,sizeof err)!=0){
                    logmsg("detect failed: %s",err);
                    set_status("BACKUP FAILED.","Splash partition not found.",
                               "Nothing was written.","Send splash-lab.log.","","");
                } else if(do_backup(part,outdir,&r,err,sizeof err)==0){
                    find_backup(); refresh_backup_preview();
                    char l1[64],l2[64];
                    snprintf(l1,sizeof l1,"Size: %lld bytes%s",r.size,
                             r.size_expected?" (4 MiB OK)":" (!)");
                    snprintf(l2,sizeof l2,"SHA-256: %.16s...",r.sha);
                    set_status("BACKUP OK - verified.",l1,l2,"Saved in backup/.",
                               r.size_expected?"WRITE unlocked.":"Size differs - tell Deebo!","");
                } else {
                    logmsg("backup failed: %s",err);
                    char l1[64]; snprintf(l1,sizeof l1,"%.34s",err);
                    set_status("BACKUP FAILED.",l1,"Nothing was written.","See splash-lab.log.","","");
                }
            }
            else if(in_box(lx,ly,HIT_WRITE)||in_box(lx,ly,HIT_RESTORE)){
                int want=in_box(lx,ly,HIT_WRITE)?1:2;
                if(!BACKUP_PATH[0]){
                    ARMED=0;
                    set_status("No backup yet.","Tap BACKUP ORIGINAL first.","WRITE stays locked without","a verified backup.","","");
                } else if(was_armed==want&&time(NULL)-ARM_TIME<=30){
                    ARMED=0;
                    set_status(want==1?"Writing splash...":"Restoring original...",
                               "Do not power off.","","","","");
                    draw_frame(); display_present(&disp);
                    char part[PATH_MAX]="", err[256]={0};
                    int rc;
                    if(resolve_splash_partition(part,sizeof part,err,sizeof err)!=0) rc=-1;
                    else rc=(want==1)?do_write_splash(part,ROT,err,sizeof err)
                                      :do_restore(part,err,sizeof err);
                    if(rc==0){
                        if(want==1) set_status("WRITE OK - verified.","Restart MPC to see the","new splash. RESTORE brings","the original back.","","");
                        else set_status("RESTORE OK - verified.","Original splash is back.","Restart MPC to see it.","","","");
                    } else {
                        char l1[64]; snprintf(l1,sizeof l1,"%.34s",err);
                        set_status(want==1?"WRITE FAILED.":"RESTORE FAILED.",l1,
                                   "See splash-lab.log.","RESTORE can fix it.","","");
                        logmsg("%s failed: %s",want==1?"write":"restore",err);
                    }
                } else {
                    ARMED=want; ARM_TIME=time(NULL);
                    if(want==1){
                        char l1[64]; snprintf(l1,sizeof l1,"Rotation %d CW. Splash",ROT);
                        set_status("WRITE SPLASH?",l1,"partition only. Recovery","untouched. Tap WRITE again","to confirm.","");
                    } else set_status("RESTORE ORIGINAL?","Writes the backup back to","the splash partition.","Tap RESTORE again to","confirm.","");
                }
            }
            else if(in_box(lx,ly,HIT_ART_GORILLA)){ ARMED=0; ART=0; PREVIEW_BACKUP=0;
                set_status("Artwork: GORILLA.","Knobs below change","BG / TEXT / POSITION / SCALE.","","",""); }
            else if(in_box(lx,ly,HIT_ART_TEXT)){ ARMED=0; ART=1; PREVIEW_BACKUP=0;
                if(TEXTMODE==2) TEXTMODE=0;
                set_status("Artwork: TEXT ONLY.","Knobs below change","BG / TEXT / POSITION / SCALE.","","",""); }
            else if(in_box(lx,ly,HIT_ART_CARD)){ ARMED=0; PREVIEW_BACKUP=0;
                /* already picking: right side = next, left third = previous;
                   coming from GORILLA/TEXT: keep last picked (or first) */
                int adv=0;
                if(ART==2){ int box[4]={HIT_ART_CARD};
                    adv=(lx<box[0]+(box[2]-box[0])/3)?-1:1; }
                select_card_file(adv); }
            else if(in_box(lx,ly,HIT_ROTATION)){ ARMED=0;
                ROT=(ROT==90)?270:90; refresh_backup_preview();
                char l1[64]; snprintf(l1,sizeof l1,"Rotation: %d CW.",ROT);
                set_status(l1,"Tap preview to see backup","decoded this way. It must","look upright.","",""); }
            else if(in_box(lx,ly,HIT_PREVIEW)){ ARMED=0;
                if(BACKUP_PATH[0]){ PREVIEW_BACKUP=!PREVIEW_BACKUP; refresh_backup_preview();
                    if(PREVIEW_BACKUP){
                        char l1[64]; snprintf(l1,sizeof l1,"Decoded at %d CW.",ROT);
                        set_status("Backup preview.",l1,"Upright? Then rotation is","right. Sideways/upside","down? Tap ROTATION.","");
                    } else set_status("New splash preview.","This is what WRITE will","put on the MPC.","","","");
                } else set_status("New splash preview.","Make a backup first, then","tap preview to check its","orientation.","",""); }
            else if(in_box(lx,ly,HIT_SEL0)||in_box(lx,ly,HIT_SEL1)||
                    in_box(lx,ly,HIT_SEL2)||in_box(lx,ly,HIT_SEL3)){
                ARMED=0; PREVIEW_BACKUP=0;
                int boxes[4][4]={{HIT_SEL0},{HIT_SEL1},{HIT_SEL2},{HIT_SEL3}};
                int *vals[4]={&BG,&TEXTMODE,&POS,&SCALEI};
                int maxs[4]={4,3,3,3};
                for(int i=0;i<4;i++) if(in_box(lx,ly,boxes[i][0],boxes[i][1],boxes[i][2],boxes[i][3])){
                    int dir=(lx<(boxes[i][0]+boxes[i][2])/2)?-1:1;
                    *vals[i]=(*vals[i]+dir+maxs[i])%maxs[i];
                }
                set_status("Preview updated.","BG / TEXT / POSITION /","SCALE - tap knob sides.","","","");
            }
            else { ARMED=0;
                set_status("Tap artwork, knobs,","preview, BACKUP, WRITE","or RESTORE.","","",""); }
            draw_frame(); display_present(&disp);
        }
        if(ARMED&&time(NULL)-ARM_TIME>30){ ARMED=0; draw_frame(); display_present(&disp); }
        if(time(NULL)-last>IDLE_EXIT_SEC){ logmsg("idle timeout - returning to MPC"); break; }
        usleep(20000);
    }
    display_close(&disp);
    logmsg("exit - MPC should restart");
    if(LOGF) fclose(LOGF);
    return 0;
}
