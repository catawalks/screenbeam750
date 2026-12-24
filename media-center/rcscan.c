/* rcscan: find and watch the shared REFCLOCK (128 bytes, big-endian) of a running player via /dev/mem.
 *   rcscan scan                      list candidates (thresholds 0x7fffffff at +68/+72, byte 116 = 0xAE/0xAF)
 *   rcscan watch <phys> [n] [ms]     print the clock fields n times
 *   rcscan hex <phys> [n]           hex bytes
 *   rcscan auto                      wait for a live clock, then watch it (env RC_N, RC_MS; RC_SET116=<byte> rewrites the magic byte first)
 *   rcscan set8 <phys> <off> <byte>  write one byte (RAM only)
 * Layout (rpc_common.h): RCD 0, GPTSTimeout 16, videoSystemPTS 24, audioSystemPTS 32, videoRPTS 40, audioRPTS 48,
 * mastership 64 (system, video, audio, masterState), free-run thresholds 68/72, masterGPTS 80, reserved 112.. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
static long long be64(const unsigned char *p){long long v=0;int i;for(i=0;i<8;i++)v=(v<<8)|p[i];return v;}
static unsigned be32(const unsigned char *p){return (p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3];}
int main(int c,char**v){
  int fd=open("/dev/mem",O_RDWR|O_SYNC); if(fd<0||c<2){perror("mem");return 1;}
  if(!strcmp(v[1],"scan")){
    unsigned long a; for(a=(c>2?strtoul(v[2],0,0):0x00100000);a<0x10000000;a+=0x100000){
      unsigned char*m=mmap(0,0x100000,PROT_READ,MAP_SHARED,fd,a); unsigned o; if(m==MAP_FAILED)continue;
      for(o=0;o+128<=0x100000;o+=4){unsigned char*p=m+o;
        if((p[116]==0xaf||p[116]==0xae)&&!p[117]&&!p[118]&&!p[119]&&p[64]<7&&p[65]<7&&p[66]<7&&p[67]<2&&(p[0]==0||p[0]==0xff)&&(p[1]==0||p[1]==0xff)&&(p[24]==0||p[24]==0xff)&&(p[32]==0||p[32]==0xff)&&(p[25]==0||p[25]==0xff)&&(p[33]==0||p[33]==0xff))
          printf("candidate 0x%08lx  RCD=%lld vPTS=%lld aPTS=%lld master=%02x%02x%02x%02x fr=%x/%x\n",a+o,be64(p),be64(p+24),be64(p+32),p[64],p[65],p[66],p[67],be32(p+68),be32(p+72));}
      munmap(m,0x100000);}
    return 0;}
  int avsync=!strcmp(v[1],"avsync"); if(avsync)v[1]="auto";
  if(!strcmp(v[1],"auto")){
    unsigned long a,found=0; int t; unsigned char*m=mmap(0,0xc00000,PROT_READ,MAP_SHARED,fd,0x0f400000); if(m==MAP_FAILED){perror("mmap");return 1;}
    for(t=0;t<300&&!found;t++){unsigned o; for(o=0;o+128<=0xc00000;o+=4){unsigned char*p=m+o;
        if((p[116]==0xaf||p[116]==0xae)&&!p[117]&&!p[118]&&!p[119]&&(p[65]||p[66])&&p[64]<7&&p[65]<7&&p[66]<7&&p[67]<2&&(p[0]==0||p[0]==0xff)&&(p[1]==0||p[1]==0xff)&&be32(p+68)==0x2932e0){found=0x0f400000+o;break;}}
      if(!found)usleep(100000);}
    if(!found){printf("auto: no live clock\n");return 1;}
    printf("auto: clock at 0x%08lx after %d polls\n",found,t); static char buf[16]; sprintf(buf,"0x%lx",found); v[2]=buf; v[1]="watch"; c=3; }
  if(!strcmp(v[1],"mon")){ /* mon <ms> <n> <phys>... : sample big-endian RAM words (all within one 16MB window from the first address's MB) + PCR 90k */
    int ms=atoi(v[2]),n=atoi(v[3]),i,k; unsigned long base=strtoul(v[4],0,0)&~0xfffffUL; unsigned char*m=mmap(0,0x1000000,PROT_READ,MAP_SHARED,fd,base);
    volatile unsigned*mis=mmap(0,0x1000,PROT_READ,MAP_SHARED,fd,0x1801b000); if(m==MAP_FAILED||mis==MAP_FAILED){perror("mmap");return 1;}
    for(i=0;i<n;i++){printf("%u",mis[0x584/4]);for(k=4;k<c;k++){unsigned long a=strtoul(v[k],0,0);printf(" %08x",be32(m+(a-base)));}printf("\n");usleep(ms*1000);}
    return 0;}
  if(!strcmp(v[1],"rings")){ /* rings <n> <ms> : find RINGBUFFER_HEADERs (magic 0xdeadbeef) in the app pool, print wp/rp when they change */
    int n=c>2?atoi(v[2]):50,ms=c>3?atoi(v[3]):200,i,k,nh=0; unsigned long o,h[48]; unsigned last[48][5];
    unsigned long rb=getenv("RING_BASE")?strtoul(getenv("RING_BASE"),0,0):0x0f400000,rs=getenv("RING_SIZE")?strtoul(getenv("RING_SIZE"),0,0):0xc00000;
    unsigned char*m=mmap(0,rs,PROT_READ,MAP_SHARED,fd,rb); volatile unsigned*mis=mmap(0,0x1000,PROT_READ,MAP_SHARED,fd,0x1801b000);
    if(m==MAP_FAILED||mis==MAP_FAILED){perror("mmap");return 1;}
    for(o=0;o+64<=rs&&nh<48;o+=4){unsigned char*p=m+o; unsigned bg=be32(p+4)&0x1fffffff,sz=be32(p+8),id=be32(p+12),nr=be32(p+20),w=be32(p+16)&0x1fffffff,r0=be32(p+32)&0x1fffffff;
      if(bg<0x00100000||bg>=0x10000000||sz<0x1000||sz>0x1000000||(sz&0xff)||id>8||nr<1||nr>4||w<bg||w>=bg+sz||r0<bg||r0>=bg+sz)continue; h[nh]=o; printf("ring %d @0x%08lx begin=%08x size=%x id=%u nrp=%u\n",nh,rb+o,be32(p+4),sz,id,nr); nh++;}
    memset(last,0xff,sizeof last);
    for(i=0;i<n;i++){ for(k=0;k<nh;k++){unsigned char*p=m+h[k]; unsigned cur[5]={be32(p+16)&0x1fffffff,be32(p+32)&0x1fffffff,be32(p+36)&0x1fffffff,be32(p+40)&0x1fffffff,be32(p+44)&0x1fffffff};
        if(memcmp(cur,last[k],sizeof cur)){unsigned b=be32(p+4)&0x1fffffff; printf("%u r%d wp=%x rp=%x %x %x %x\n",mis[0x590/4],k,cur[0]-b,cur[1]-b,cur[2]-b,cur[3]-b,cur[4]-b); memcpy(last[k],cur,sizeof cur);} }
      fflush(stdout); usleep(ms*1000);}
    return 0;}
  if(!strcmp(v[1],"findw")){ /* findw <phys base> <size> <w1> [w2 w3 w4] : find consecutive big-endian words in RAM */
    unsigned long fb=strtoul(v[2],0,0),fs=strtoul(v[3],0,0),o; int nw=c-4,k,hits=0; unsigned w[4]; for(k=0;k<nw&&k<4;k++)w[k]=strtoul(v[4+k],0,0);
    unsigned char*m=mmap(0,fs,PROT_READ,MAP_SHARED,fd,fb); if(m==MAP_FAILED){perror("mmap");return 1;}
    for(o=0;o+16<=fs&&hits<40;o+=4){ for(k=0;k<nw&&k<4;k++)if(be32(m+o+4*k)!=w[k])break; if(k==nw||k==4){printf("0x%08lx\n",fb+o);hits++;} }
    return 0;}
  if(!strcmp(v[1],"reg")||!strcmp(v[1],"regw")){ /* SoC registers (native 32-bit words). ONLY registers named in the GPL *_reg.h! */
    unsigned long ra=strtoul(v[2],0,0); volatile unsigned*r=mmap(0,0x1000,PROT_READ|PROT_WRITE,MAP_SHARED,fd,ra&~0xfffUL); if(r==MAP_FAILED){perror("mmap");return 1;}
    unsigned ix=(ra&0xfff)>>2; int k;
    if(v[1][3]=='w'){unsigned w=strtoul(v[3],0,0);printf("[%08lx] %08x -> %08x\n",ra,r[ix],w);r[ix]=w;return 0;}
    int nn=c>3?atoi(v[3]):1; for(k=0;k<nn;k++)printf("%08lx: %08x\n",ra+4*k,r[ix+k]); return 0;}
  unsigned long a=strtoul(v[2],0,0), pg=a&~0xfffUL; if(a>=0x10000000)return 1;
  unsigned char*m=mmap(0,0x2000,PROT_READ|PROT_WRITE,MAP_SHARED,fd,pg); if(m==MAP_FAILED){perror("mmap");return 1;}
  unsigned char*p=m+(a-pg);
  unsigned*mis=mmap(0,0x1000,PROT_READ,MAP_SHARED,fd,0x1801b000);
  if(avsync){ /* wait for playback start, then anchor a realtime clock: RCD = aeiRCD = pts - now(PCR 90k); optional video slave (AV_SLAVE=1), AV_LEAD=ticks */
    volatile unsigned*r=(volatile unsigned*)mis; long long v0=be64(p+24),a0=be64(p+32),ar0=be64(p+48); int t,slave=getenv("AV_SLAVE")?atoi(getenv("AV_SLAVE")):1; long long lead=getenv("AV_LEAD")?atoll(getenv("AV_LEAD")):0;
    for(t=0;t<30000;t++){ if(be64(p+24)!=v0||be64(p+32)!=a0||be64(p+48)!=ar0)break; usleep(4000);}
    long long vs=be64(p+24), now=r[0x570/4]?(((long long)r[0x594/4]<<32)|r[0x590/4]):(((long long)r[0x55c/4]<<32)|r[0x558/4]);
    long long R=(vs>0?vs:0)-now+lead; int k; unsigned char b[8]; for(k=0;k<8;k++)b[k]=(unsigned char)(R>>(56-8*k));
    memcpy(p+0x78,b,8); memcpy(p,b,8); if(slave){p[65]=0; p[116]=getenv("AV_MAGIC")?strtoul(getenv("AV_MAGIC"),0,0):0xae;}
    printf("avsync: start after %d polls v0=%lld vs=%lld a0=%lld as=%lld ar0=%lld ar=%lld now=%lld R=%lld slave=%d m=%02x%02x%02x%02x r71=%02x r73=%02x\n",t,v0,vs,a0,be64(p+32),ar0,be64(p+48),now,R,slave,p[64],p[65],p[66],p[67],p[0x71],p[0x73]);
    fflush(stdout); }
  if(!strcmp(v[1],"hex")){int k,n2=c>3?atoi(v[3]):16;for(k=0;k<n2;k++)printf("%02x%s",p[k],(k&3)==3?" ":"");printf("\n");return 0;}
  if(getenv("RC_SET116")){printf("[116] %02x -> ",p[116]);p[116]=strtoul(getenv("RC_SET116"),0,0);printf("%02x\n",p[116]);}
  if(!strcmp(v[1],"set8")){int o=atoi(v[3]);printf("[%d] %02x -> ",o,p[o]);p[o]=strtoul(v[4],0,0);printf("%02x\n",p[o]);return 0;}
  if(!strcmp(v[1],"nop")){int nw=c>3?atoi(v[3]):1,k;for(k=0;k<nw;k++){printf("[%08lx] %02x%02x%02x%02x -> 00000000\n",a+k*4,p[k*4],p[k*4+1],p[k*4+2],p[k*4+3]);p[k*4]=p[k*4+1]=p[k*4+2]=p[k*4+3]=0;}return 0;}
  if(!strcmp(v[1],"setw")){unsigned w=strtoul(v[3],0,0);printf("[%08lx] %02x%02x%02x%02x -> %08x\n",a,p[0],p[1],p[2],p[3],w);p[0]=w>>24;p[1]=w>>16;p[2]=w>>8;p[3]=w;return 0;}
  int n=c>3?atoi(v[3]):10, ms=c>4?atoi(v[4]):500, i; if(getenv("RC_N"))n=atoi(getenv("RC_N")); if(getenv("RC_MS"))ms=atoi(getenv("RC_MS"));
  for(i=0;i<n;i++){
    unsigned lo=mis[0x540/4], hi=mis[0x544/4]; long long now=((long long)hi<<32)|lo, rcd=be64(p);
    unsigned glo=mis[0x558/4], ghi=mis[0x55c/4]; long long gpts=((long long)ghi<<32)|glo;   /* firmware GPTS 0xb801b558 */
    long long pcr=mis[0x570/4]?(long long)mis[0x590/4]:gpts;   /* the 90k counter the firmware really uses (PCR block when enabled) */
    printf("GPTS=%lld RCD=%lld vSys=%lld aSys=%lld vRPTS=%lld aRPTS=%lld m=%02x%02x%02x%02x now=%lld r=%02x%02x pcr=%lld clk=%lld aei=%lld vL=%lld r70=%02x%02x%02x%02x\n",
      gpts,rcd,be64(p+24),be64(p+32),be64(p+40),be64(p+48),p[64],p[65],p[66],p[67],now,p[116],p[117],pcr,pcr+rcd,be64(p+0x78),be64(p+0x50),p[0x70],p[0x71],p[0x72],p[0x73]);
    fflush(stdout); usleep(ms*1000);}
  return 0;}
