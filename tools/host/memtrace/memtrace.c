/* SPDX-License-Identifier: MIT */
/* LD_PRELOAD tracer (gcc -m32 -shared -fPIC -fno-omit-frame-pointer): MT_S seconds after start it writes every
 * live heap block with guessed callers to MT_OUT. Read it with report.py <file> <program>. */
#define _GNU_SOURCE
#include <errno.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <string.h>
/* wraps tacrt_* via gdb-free LD_PRELOAD on libc malloc: live blocks table, stack words as call chain */
extern void*__libc_malloc(size_t);extern void __libc_free(void*);extern void*__libc_realloc(void*,size_t);extern void*__libc_calloc(size_t,size_t);
#define N (1<<18)
static struct{void*p;unsigned n;unsigned c[6];}t[N];static pthread_mutex_t m=PTHREAD_MUTEX_INITIALIZER;static unsigned live,peak;
static void add(void*p,size_t n,unsigned*sp){if(!p)return;pthread_mutex_lock(&m);unsigned h=((unsigned)p>>3)*2654435761u>>14;while(t[h].p&&t[h].p!=(void*)1)h=(h+1)&(N-1);t[h].p=p;t[h].n=n;int k=0;for(int i=0;i<400&&k<6;i++){unsigned v=sp[i];if(v>0x8048000&&v<0x8380000&&*(unsigned char*)(v-5)==0xe8)t[h].c[k++]=v;}while(k<6)t[h].c[k++]=0;live+=n;if(live>peak)peak=live;pthread_mutex_unlock(&m);}
static void del(void*p){if(!p)return;pthread_mutex_lock(&m);unsigned h=((unsigned)p>>3)*2654435761u>>14;while(t[h].p&&t[h].p!=p)h=(h+1)&(N-1);if(t[h].p==p){t[h].p=(void*)1;live-=t[h].n;}pthread_mutex_unlock(&m);}
#define SP ((unsigned*)__builtin_frame_address(0))
void*malloc(size_t n){void*p=__libc_malloc(n);add(p,n,SP);return p;}
void free(void*p){del(p);__libc_free(p);}
void*calloc(size_t a,size_t b){void*p=__libc_calloc(a,b);add(p,a*b,SP);return p;}
void*realloc(void*q,size_t n){del(q);void*p=__libc_realloc(q,n);add(p,n,SP);return p;}
static void*w(void*a){(void)a;struct timespec s={atoi(getenv("MT_S")),0};nanosleep(&s,0);FILE*f=fopen(getenv("MT_OUT"),"w");fprintf(f,"live %u peak %u\n",live,peak);for(int i=0;i<N;i++)if(t[i].p>(void*)1){fprintf(f,"%u",t[i].n);for(int k=0;k<6;k++)fprintf(f," %x",t[i].c[k]);fputs(" #",f);for(unsigned k=0;k<12&&k<t[i].n;k++)fprintf(f,"%02x",((unsigned char*)t[i].p)[k]);fputc('\n',f);}fclose(f);return 0;}
__attribute__((constructor))static void c(void){if(getenv("MT_OUT")&&strstr(program_invocation_name,"totala")){pthread_t x;pthread_create(&x,0,w,0);}}
