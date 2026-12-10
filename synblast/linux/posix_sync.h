#ifndef SYNBLAST_POSIX_SYNC_H
#define SYNBLAST_POSIX_SYNC_H
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#include <errno.h>
#include <stdatomic.h>
#include <unistd.h>
#include <string.h>
typedef uint32_t DWORD;
typedef uint64_t ULONGLONG;
typedef uint32_t (*SB_THREAD_FN)(void *);
typedef void *LPVOID;
typedef int BOOL;
typedef long LONG;
typedef struct sb_waitable { int kind, signaled, manual; pthread_mutex_t mutex; pthread_cond_t cond; pthread_t thread; int joined, finished; uint32_t result; SB_THREAD_FN fn; void *arg; } *HANDLE;
typedef pthread_mutex_t SRWLOCK;
typedef pthread_cond_t CONDITION_VARIABLE;
#define WINAPI
#define TRUE 1
#define FALSE 0
#define INFINITE UINT32_MAX
#define WAIT_OBJECT_0 0
#define WAIT_TIMEOUT 258
#define WAIT_FAILED UINT32_MAX
#define SRWLOCK_INIT PTHREAD_MUTEX_INITIALIZER
static inline void InitializeSRWLock(SRWLOCK *m){pthread_mutex_init(m,NULL);}
static inline void AcquireSRWLockExclusive(SRWLOCK *m){pthread_mutex_lock(m);}
static inline void AcquireSRWLockShared(SRWLOCK *m){pthread_mutex_lock(m);}
static inline void ReleaseSRWLockExclusive(SRWLOCK *m){pthread_mutex_unlock(m);}
static inline void ReleaseSRWLockShared(SRWLOCK *m){pthread_mutex_unlock(m);}
static inline void InitializeConditionVariable(CONDITION_VARIABLE *c){pthread_cond_init(c,NULL);}
static inline void WakeConditionVariable(CONDITION_VARIABLE *c){pthread_cond_signal(c);}
static inline void WakeAllConditionVariable(CONDITION_VARIABLE *c){pthread_cond_broadcast(c);}
static inline int sb_cond_wait(CONDITION_VARIABLE *c,SRWLOCK *m,DWORD ms){if(ms==INFINITE)return pthread_cond_wait(c,m)==0; struct timespec t; clock_gettime(CLOCK_REALTIME,&t); t.tv_sec+=ms/1000; t.tv_nsec+=(long)(ms%1000)*1000000L; if(t.tv_nsec>=1000000000L){t.tv_sec++;t.tv_nsec-=1000000000L;} return pthread_cond_timedwait(c,m,&t)==0;}
#define SleepConditionVariableSRW(c,m,ms,flags) sb_cond_wait((c),(m),(ms))
static inline void *sb_thread_entry(void *p){HANDLE h=p; uint32_t r=h->fn(h->arg); pthread_mutex_lock(&h->mutex);h->result=r;h->finished=1;pthread_cond_broadcast(&h->cond);pthread_mutex_unlock(&h->mutex);return NULL;}
static inline HANDLE CreateEvent(void *a,BOOL manual,BOOL initial,const char *name){(void)a;(void)name;HANDLE h=calloc(1,sizeof(*h));if(!h)return NULL;h->kind=1;h->manual=manual;h->signaled=initial;pthread_mutex_init(&h->mutex,NULL);pthread_cond_init(&h->cond,NULL);return h;}
static inline HANDLE CreateThread(void *a,size_t stack,SB_THREAD_FN fn,void *arg,DWORD flags,DWORD *id){(void)a;(void)stack;(void)flags;(void)id;HANDLE h=calloc(1,sizeof(*h));if(!h)return NULL;h->kind=2;h->fn=fn;h->arg=arg;pthread_mutex_init(&h->mutex,NULL);pthread_cond_init(&h->cond,NULL);if(pthread_create(&h->thread,NULL,sb_thread_entry,h)){free(h);return NULL;}return h;}
static inline BOOL SetEvent(HANDLE h){if(!h)return 0;pthread_mutex_lock(&h->mutex);h->signaled=1;pthread_cond_broadcast(&h->cond);pthread_mutex_unlock(&h->mutex);return 1;}
static inline BOOL ResetEvent(HANDLE h){if(!h)return 0;pthread_mutex_lock(&h->mutex);h->signaled=0;pthread_mutex_unlock(&h->mutex);return 1;}
static inline DWORD WaitForSingleObject(HANDLE h,DWORD ms){if(!h)return WAIT_FAILED;pthread_mutex_lock(&h->mutex);int ready=h->kind==1?h->signaled:h->finished;if(ms==INFINITE){while(!ready){pthread_cond_wait(&h->cond,&h->mutex);ready=h->kind==1?h->signaled:h->finished;}}else if(ms){struct timespec t;clock_gettime(CLOCK_REALTIME,&t);t.tv_sec+=ms/1000;t.tv_nsec+=(long)(ms%1000)*1000000L;if(t.tv_nsec>=1000000000L){t.tv_sec++;t.tv_nsec-=1000000000L;}while(!ready){int e=pthread_cond_timedwait(&h->cond,&h->mutex,&t);if(e==ETIMEDOUT)break;ready=h->kind==1?h->signaled:h->finished;}}ready=h->kind==1?h->signaled:h->finished;if(ready&&h->kind==1&&!h->manual)h->signaled=0;pthread_mutex_unlock(&h->mutex);if(ready&&h->kind==2&&!h->joined){pthread_join(h->thread,NULL);h->joined=1;}return ready?WAIT_OBJECT_0:WAIT_TIMEOUT;}
static inline DWORD WaitForMultipleObjects(DWORD n,const HANDLE *h,BOOL all,DWORD ms){struct timespec start;clock_gettime(CLOCK_MONOTONIC,&start);uint64_t begin=(uint64_t)start.tv_sec*1000+(uint64_t)start.tv_nsec/1000000;for(;;){DWORD ready=0,first=WAIT_OBJECT_0;int complete=1;for(DWORD i=0;i<n;i++){if(WaitForSingleObject(h[i],0)==WAIT_OBJECT_0){ready++;if(ready==1)first=WAIT_OBJECT_0+i;}else complete=0;}if(all?complete:ready!=0)return all?WAIT_OBJECT_0:first;struct timespec now;clock_gettime(CLOCK_MONOTONIC,&now);uint64_t cur=(uint64_t)now.tv_sec*1000+(uint64_t)now.tv_nsec/1000000;if(ms!=INFINITE&&cur-begin>=ms)return WAIT_TIMEOUT;struct timespec ts={0,1000000};nanosleep(&ts,NULL);}}
static inline void CloseHandle(HANDLE h){if(!h)return;if(h->kind==2&&!h->joined){pthread_join(h->thread,NULL);h->joined=1;}pthread_cond_destroy(&h->cond);pthread_mutex_destroy(&h->mutex);free(h);}
static inline BOOL GetExitCodeThread(HANDLE h,DWORD *code){if(!h||h->kind!=2||!code)return FALSE;pthread_mutex_lock(&h->mutex);*code=h->finished?h->result:259u;pthread_mutex_unlock(&h->mutex);return TRUE;}
static inline LONG InterlockedCompareExchange(volatile LONG *p,LONG v,LONG c){return __atomic_compare_exchange_n(p,&c,v,0,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST)?c:*p;}
static inline LONG InterlockedExchange(volatile LONG *p,LONG v){return __atomic_exchange_n(p,v,__ATOMIC_SEQ_CST);}
static inline uint64_t GetTickCount64(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000+(uint64_t)t.tv_nsec/1000000;}
static inline void Sleep(DWORD ms){struct timespec t={(time_t)(ms/1000),(long)(ms%1000)*1000000L};nanosleep(&t,NULL);}
#endif
