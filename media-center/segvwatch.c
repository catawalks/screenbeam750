/* segvwatch <pid> : attach to every thread of a process (2.6.12, MIPS o32), let it run, and when a thread gets
 * SIGSEGV/SIGABRT/SIGBUS print its registers (epc, ra, a0-a3, t9, sp, gp) and a few stack words, then detach all
 * (the signal is delivered as usual). Used to find the caller of a NULL function pointer in DvdPlayer. 2026-12-15 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <signal.h>
#include <errno.h>
#include <sys/ptrace.h>
#include <sys/wait.h>
#include <unistd.h>
#ifndef __WALL
#define __WALL 0x40000000
#endif
static int tids[256], nt;
static long reg(int t,int r){ errno=0; return ptrace(PTRACE_PEEKUSER,t,(void*)(long)r,0); }
int main(int c,char**v){
  int pid=atoi(v[1]),i,st; char p[64]; DIR*d; struct dirent*e;
  /* 2.6.12 has no /proc/<pid>/task on LinuxThreads-style setups: threads are separate pids; take all pids whose name matches */
  d=opendir("/proc"); while((e=readdir(d))){ int t=atoi(e->d_name); FILE*f; char nm[64]="";
    if(t<=0)continue; (void)f; sprintf(p,"/proc/%d/exe",t); { int n=readlink(p,nm,63); if(n<=0)continue; nm[n]=0; }
    if((t==pid||strstr(nm,c>2?v[2]:"DvdPlayer"))&&nt<256)tids[nt++]=t; }
  for(i=0;i<nt;i++){ if(ptrace(PTRACE_ATTACH,tids[i],0,0)){tids[i]=0;continue;} waitpid(tids[i],&st,__WALL); ptrace(0x4200/*SETOPTIONS*/,tids[i],0,(void*)0x8/*TRACECLONE*/); ptrace(PTRACE_CONT,tids[i],0,0); }
  fprintf(stderr,"segvwatch: watching %d threads\n",nt);
  for(;;){ int t=waitpid(-1,&st,__WALL); int sig;
    if(t<0)break; if(!WIFSTOPPED(st))continue; sig=WSTOPSIG(st);
    for(i=0;i<nt;i++)if(tids[i]==t)break; if(i==nt&&nt<256){tids[nt++]=t; ptrace(0x4200,t,0,(void*)0x8);}
    if(sig==SIGSEGV||sig==SIGABRT||sig==SIGBUS||sig==SIGILL){
      long sp=reg(t,29); int k;
      printf("thread %d signal %d: epc=%08lx ra=%08lx t9=%08lx a0=%08lx a1=%08lx a2=%08lx a3=%08lx s0=%08lx s1=%08lx sp=%08lx gp=%08lx\n",
        t,sig,reg(t,64),reg(t,31),reg(t,25),reg(t,4),reg(t,5),reg(t,6),reg(t,7),reg(t,16),reg(t,17),sp,reg(t,28));
      printf("stack:"); for(k=0;k<48;k++){ long w=ptrace(PTRACE_PEEKDATA,t,(void*)(sp+4*k),0); printf(" %08lx",w);} printf("\n"); fflush(stdout);
      for(i=0;i<nt;i++)if(tids[i])ptrace(PTRACE_DETACH,tids[i],0,(void*)(long)(tids[i]==t?sig:0));
      return 0; }
    ptrace(PTRACE_CONT,t,0,(void*)(long)(sig==SIGSTOP||sig==SIGTRAP?0:sig)); }
  return 0; }
