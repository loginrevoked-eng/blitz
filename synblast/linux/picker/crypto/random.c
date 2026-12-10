#include "random.h"
#include <errno.h>
#include <stdlib.h>
#include <sys/random.h>
static uint64_t random_value(void) { uint64_t v; size_t n=0; while(n<sizeof v) { ssize_t r=getrandom((char*)&v+n,sizeof v-n,0); if(r<0 && errno==EINTR) continue; if(r<=0) abort(); n+=(size_t)r; } return v; }
uint64_t random_u64(uint64_t lower,uint64_t upper) { if(lower>upper) abort(); uint64_t range=upper-lower+1; if(!range)return random_value(); uint64_t threshold=-range%range,v; do{v=random_value();}while(v<threshold); return lower+v%range; }
uint32_t feistel_seed(void) { return (uint32_t)random_u64(0,UINT32_MAX); }
