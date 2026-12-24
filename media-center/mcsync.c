/* mcsync - A/V sync helper for the stock media-center player (DvdPlayer) on our OS.   See MEDIA_CENTER.md 2026-12-14.
 *
 * Why: the A/V firmware of this box is Actiontec's screen-mirroring build. Left alone, file playback runs the
 * video at 2x (the video-out "masters" the clock and shows one picture per refresh) and throws most audio away.
 * The synchronised paths are still in the firmware; they only need three things, which this daemon provides:
 *
 *  1. Audio firmware (AO 1.4.34), two RAM words (re-applied whenever the firmware is reloaded, never written to NAND):
 *       0x81b26030  bnez -> nop    : no "mute/flush at beginning" (it discards the first second(s) of every stream)
 *       0x81b776f0  beqz -> b      : no "[WFD][DEC] in ring buffer almost full, flush it"
 *       0x81b08ae4  beq -> nop     : the MPEG audio decoder skips layer 3 (MP3) on purpose; let it decode
 *       0x81b08b38  beq -> nop     : ... and let it hand the decoded layer 3 frames downstream
 *       0x81b574f4  break -> nop   : no assert (audio CPU crash) when the playback speed is not 1x
 *  2. In the shared reference clock (REFCLOCK, 128 bytes, big-endian) of the running playback:
 *       byte 65  (video mastership) = 0  -> the video-out takes its slave path (clock = 90k counter + RCD)
 *       byte 116 (Actiontec magic)  = 0xAE -> normal picture selection by PTS (0xAF = one picture per refresh)
 *       byte 0x71 bit0              = 1  -> the audio-out uses the "global RCD" at +0x78
 *  3. A realtime clock: RCD (+0) = aeiRCD (+0x78) = PTS - now, written once when playback starts and again
 *     after a discontinuity (seek, resume after pause). "now" = the PCR 90 kHz counter both coprocessors use
 *     (MIS 0xb801b590 when 0xb801b570 != 0, else 0xb801b558).
 *
 * Usage: mcsync [-f] [-v]      -f = stay in the foreground, -v = log every anchor decision
 * Log: /tmp/mcsync.log. Stop it with kill (mcstart.sh stop does). It only ever touches /dev/mem (RAM + reading
 * the named MIS timer registers); nothing persistent.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <stdarg.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/time.h>

#define POOL   0x0f400000UL          /* where the app's shared (pli) memory lives: refclocks are found in here */
#define POOLSZ 0x00c00000UL
#define AFW    0x01b00000UL          /* audio firmware image (ACPU 0x81b00000) */
#define AFWSZ  0x00100000UL
#define AHEAP  0x0d000000UL          /* audio firmware heap (decoder objects) */
#define AHEAPSZ 0x00200000UL
#define NC 8

static volatile unsigned *mis; static unsigned char *pool, *afw, *aheap; static FILE *lg; static int verbose;
static long long be64(const unsigned char *p){long long v=0;int i;for(i=0;i<8;i++)v=(v<<8)|p[i];return v;}
static unsigned be32(const unsigned char *p){return ((unsigned)p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3];}
static void wr32(unsigned char *p,unsigned w){p[0]=w>>24;p[1]=w>>16;p[2]=w>>8;p[3]=w;}
static void wr64(unsigned char *p,long long v){int k;for(k=0;k<8;k++)p[k]=(unsigned char)(v>>(56-8*k));}
static long long pcr(void){ return mis[0x570/4] ? (((long long)mis[0x594/4]<<32)|mis[0x590/4]) : (((long long)mis[0x55c/4]<<32)|mis[0x558/4]); }
static unsigned long ms(void){struct timeval t;gettimeofday(&t,0);return t.tv_sec*1000UL+t.tv_usec/1000;}
static void say(const char *f,...){va_list a;struct timeval t;gettimeofday(&t,0);if(!lg)return;
  fprintf(lg,"%ld.%03ld ",(long)t.tv_sec,(long)t.tv_usec/1000);va_start(a,f);vfprintf(lg,f,a);va_end(a);fputc('\n',lg);fflush(lg);}

static int valid(const unsigned char *p){
  return (p[116]==0xae||p[116]==0xaf)&&!p[117]&&p[64]<7&&p[65]<7&&p[66]<7&&p[67]<2&&(p[65]||p[66])&&
         be32(p+68)==0x2932e0&&(p[0]==0||p[0]==0xff)&&(p[1]==0||p[1]==0xff)&&(p[24]==0||p[24]==0xff)&&(p[32]==0||p[32]==0xff); }

/* a clock we already follow: the app zeroes the mastership bytes on resume, so only the stable fields are checked */
static int valid_known(const unsigned char *p){
  return (p[116]==0xae||p[116]==0xaf)&&!p[117]&&p[64]<7&&p[65]<7&&p[66]<7&&p[67]<2&&be32(p+68)==0x2932e0; }

/* audio firmware patches: {offset in image, original word, patched word} */
static const struct { unsigned long off; unsigned orig, patch; const char *what; } fwp[] = {
  { 0x26030, 0x14400011, 0x00000000, "no mute/flush at beginning" },
  { 0x776f0, 0x1040ffc6, 0x1000ffc6, "no decoder ring-almost-full flush" },
  { 0x08ae4, 0x1062006a, 0x00000000, "decode MPEG layer 3 (MP3) instead of flushing it away" },
  { 0x08b38, 0x10430004, 0x00000000, "deliver decoded MPEG layer 3 frames downstream" },
  { 0x574f4, 0x0000000d, 0x00000000, "no assert on playback speed != 1x in the post-processor (fast-forward)" },
};
static void fwpatch(void){
  static int warned; unsigned i;
  if(memcmp(afw+0xe0ee0,"1.4.34",7)){ if(!warned){say("audio firmware is not AO 1.4.34 - not patching");warned=1;} return; }
  for(i=0;i<sizeof fwp/sizeof fwp[0];i++){ unsigned w=be32(afw+fwp[i].off);
    if(w==fwp[i].patch)continue;
    if(w==fwp[i].orig){wr32(afw+fwp[i].off,fwp[i].patch);say("audio fw patch @0x%08lx %08x -> %08x (%s)",0x81b00000UL+fwp[i].off,w,fwp[i].patch,fwp[i].what);}
    else if(!warned){say("audio fw word @0x%08lx is %08x (expected %08x) - left alone",0x81b00000UL+fwp[i].off,w,fwp[i].orig);warned=1;} }
}

/* MP3/MP2: the MPEG audio decoder announces its output format (channels, bits, rate) downstream only when it
 * differs from the one it cached. The player decodes a few frames and THEN flushes before it starts, which wipes the
 * announcement downstream; the decoder never repeats it and all its PCM is thrown away (no sound, and it races
 * through the whole stream). Cure: find the cached format in the decoder object {ch, 32, rate} (+0x60), verified by
 * the frame duration it keeps at +0x224, and clear the channel count so the next frame announces again. */
static int mpgok(unsigned long o){ unsigned char *q=aheap+o; unsigned rate=be32(q+8),ft=be32(q-0x60+0x224);
  if(be32(q+4)!=0x20||rate<8000||rate>48000)return 0;
  return ft==1152u*90000/rate||ft==576u*90000/rate||ft==384u*90000/rate; }
/* returns the heap offset of the cached format (0 = not found); scans the first `lim` bytes of the heap */
static unsigned long mpgfind(unsigned long lim){
  unsigned long o;
  for(o=0x60;o+0x230<=lim;o+=4){ unsigned ch=be32(aheap+o); if(ch>=1&&ch<=8&&mpgok(o))return o; }
  return 0;
}

struct cand { unsigned long off; int used, primed, anchored, frozen, follow, fok; long long vp, ap, R, dv, hold, fa, fp; unsigned long tact, tvid, tlog, tmpg, mpg; int nmpg, nfind; long long arp; } c[NC];

static void anchor(struct cand *k,unsigned char *p,long long pts,const char *why){
  long long now=pcr(); k->R=pts-now; wr64(p+0x78,k->R); wr64(p,k->R);
  p[65]=0; p[116]=0xae; p[0x71]|=1; k->anchored=1; k->frozen=0; k->fp=0;
  say("anchor(%s) clock 0x%08lx pts=%lld now=%lld RCD=%lld",why,POOL+k->off,pts,now,k->R);
}

static void scan(int full){
  unsigned long o; unsigned step=full?4:0x20; int i;
  for(o=0;o+128<=POOLSZ;o+=step){ unsigned char *p=pool+o;
    if(p[116]!=0xae&&p[116]!=0xaf)continue; if(!valid(p))continue;
    for(i=0;i<NC;i++)if(c[i].used&&c[i].off==o)break; if(i<NC)continue;
    for(i=0;i<NC;i++)if(!c[i].used)break; if(i==NC)return;
    memset(&c[i],0,sizeof c[i]); c[i].used=1; c[i].off=o; if(verbose)say("clock candidate 0x%08lx",POOL+o); }
}

int main(int argc,char **argv){
  int fg=0,i; unsigned long tscan=0,tfw=0,tfull=0;
  for(i=1;i<argc;i++){ if(!strcmp(argv[i],"-f"))fg=1; else if(!strcmp(argv[i],"-v"))verbose=1; }
  int fd=open("/dev/mem",O_RDWR|O_SYNC); if(fd<0){perror("/dev/mem");return 1;}
  pool=mmap(0,POOLSZ,PROT_READ|PROT_WRITE,MAP_SHARED,fd,POOL);
  afw=mmap(0,AFWSZ,PROT_READ|PROT_WRITE,MAP_SHARED,fd,AFW);
  mis=mmap(0,0x1000,PROT_READ,MAP_SHARED,fd,0x1801b000);
  aheap=mmap(0,AHEAPSZ,PROT_READ|PROT_WRITE,MAP_SHARED,fd,AHEAP);
  if(pool==MAP_FAILED||afw==MAP_FAILED||mis==MAP_FAILED||aheap==MAP_FAILED){perror("mmap");return 1;}
  if(!fg){ if(fork())return 0; setsid(); }
  lg=fopen("/tmp/mcsync.log","a"); { FILE *pf=fopen("/tmp/mcsync.pid","w"); if(pf){fprintf(pf,"%d\n",(int)getpid());fclose(pf);} }
  say("mcsync started (pid %d)",(int)getpid());
  for(;;){
    unsigned long t=ms(); int active=0;
    if(t-tfw>=1000){tfw=t;fwpatch();}
    for(i=0;i<NC;i++){ struct cand *k=&c[i]; unsigned char *p; long long vs,as;
      if(!k->used)continue; p=pool+k->off;
      if(!(k->anchored?valid_known(p):valid(p))){ if(verbose||k->anchored)say("clock 0x%08lx gone",POOL+k->off); k->used=0; continue; }
      vs=be64(p+24); as=be64(p+32);
      if(!k->primed){k->primed=1;k->vp=vs;k->ap=as;k->tact=t;k->arp=be64(p+48);continue;}
      { long long ar=be64(p+48);   /* audio is being decoded but the audio-out has not started: MPEG format lost? */
        if(as!=-1){ if(k->mpg&&verbose)say("MPEG audio: output started after %d re-announces",k->nmpg); k->mpg=0; k->nmpg=0; }
        else if(k->mpg){ if(mpgok(k->mpg)){ if(be32(aheap+k->mpg)){wr32(aheap+k->mpg,0);k->nmpg++;} } else k->mpg=0; }
        else if(t-k->tmpg>=300&&k->nfind<25){ k->tmpg=t; k->nfind++; k->mpg=mpgfind(0x40000);
          if(k->mpg)say("MPEG audio decoder @0x%08lx (%u Hz): forcing format re-announce until the audio-out starts",AHEAP+k->mpg-0x60,be32(aheap+k->mpg+8)); }
        k->arp=ar; }
      if(!k->anchored){
        if(vs!=k->vp&&vs>=0){anchor(k,p,vs,"video start");k->tvid=t;k->tact=t;}
        else if(as!=k->ap&&as!=-1&&as>-900000){anchor(k,p,as,"audio start");k->tact=t;}
      }else if(vs==-1&&as==-1){ k->anchored=0; k->nfind=0; k->mpg=0; say("clock 0x%08lx stopped",POOL+k->off); }
      else{ long long now=pcr(),clk=now+k->R,d; int moved=0;
        if(vs!=k->vp&&vs>=0){ moved=1; if(vs>k->vp&&vs-k->vp<90000)k->dv=vs-k->vp; k->tvid=t;
          if(k->frozen){ k->frozen=0; say("resume at video pts=%lld (held %lu ms)",vs,t-k->tact); }
          else if(!k->follow){ d=vs-clk; if(d>45000||d<-27000)anchor(k,p,vs,"video jump"); } }
        else if(as!=k->ap&&as!=-1){ moved=1;
          if(k->frozen){ k->frozen=0; say("resume at audio pts=%lld (held %lu ms)",as,t-k->tact); }
          else if(t-k->tvid>500&&!k->follow){ d=as-clk; if(d>45000||d<-27000)anchor(k,p,as,"audio jump"); } }
        /* Trick play: at speeds != 1x the audio-out stops syncing and simply plays faster (it speed-scales).
           Measure the audio rate over 0.5 s windows; when it is clearly not 1x make the clock follow the audio,
           so the video (slave) runs at the same speed; go back to a free-running clock when it is 1x again. */
        if(as!=k->ap&&as!=-1&&!k->frozen){
          if(!k->fp||as<k->fa){k->fp=now;k->fa=as;}
          else if(now-k->fp>=45000){ long long r=(as-k->fa)*100/(now-k->fp); k->fp=now;k->fa=as;
            if(!k->follow&&(r>118||r<82)){ if(++k->fok>=2){k->follow=1;k->fok=0;say("trick play: audio runs at %lld%% - clock follows the audio",r);} }
            else if(k->follow&&r>=93&&r<=107){ if(++k->fok>=2){k->follow=0;k->fok=0;say("normal speed again (audio %lld%%)",r);} }
            else k->fok=0; }
          if(k->follow)k->R=as-now;
        }
        if(k->frozen)k->fp=0;
        if(moved)k->tact=t;
        else if(!k->frozen&&t-k->tact>=150){
          /* nothing presented for 150 ms: pause, end of stream or starvation. Hold the clock just where the next
             picture (or audio block) becomes due, so that playback continues seamlessly when it resumes. */
          k->frozen=1; k->hold=(t-k->tvid<1000&&k->vp>=0)?k->vp+(k->dv>0?k->dv:3003)+90:k->ap+6500;
          say("stall: holding the clock at %lld (video %lld audio %lld)",k->hold,k->vp,k->ap); }
        if(k->frozen)k->R=k->hold-now;
        if(p[65])p[65]=0; if(p[116]!=0xae)p[116]=0xae; if(!(p[0x71]&1))p[0x71]|=1;
        if(be64(p+0x78)!=k->R)wr64(p+0x78,k->R);
        if(be64(p)!=k->R)wr64(p,k->R);
      }
      if(verbose&&k->anchored&&t-k->tlog>=250){ k->tlog=t;
        say(" v=%lld a=%lld aR=%lld clk=%lld v-clk=%lld a-clk=%lld m=%02x%02x%02x%02x %s",vs,as,be64(p+48),pcr()+k->R,vs-(pcr()+k->R),as-(pcr()+k->R),p[64],p[65],p[66],p[67],k->frozen?"HOLD":k->follow?"FOLLOW":""); }
      k->vp=vs;k->ap=as; if(t-k->tact<1000)active=1;
    }
    if(!active&&t-tscan>=700){ int n=0,full; for(i=0;i<NC;i++)n+=c[i].used; full=(!n&&t-tfull>=30000); tscan=t; if(full)tfull=t; scan(full); }
    { int n=0; for(i=0;i<NC;i++)n+=c[i].used; usleep(n?4000:20000); }   /* fast while a clock exists (start must be caught within a tick) */
  }
}
