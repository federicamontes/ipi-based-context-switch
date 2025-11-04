#ifndef __LP_LOCK__
#define __LP_LOCK__


extern volatile unsigned int *lp_lock;


static inline unsigned int haveLock( unsigned int lp, unsigned long nprocesses, unsigned int tid){ assert(lp<nprocesses); return (lp_lock[lp*CACHE_LINE_SIZE/4]) == (tid+1); }
static inline unsigned int checkLock(unsigned int lp, unsigned long nprocesses){ return (lp_lock[lp*CACHE_LINE_SIZE/4]); }


extern __thread volatile unsigned int potential_locked_object;


static inline unsigned int tryLock( unsigned int lp, unsigned int tid){
    __sync_lock_test_and_set(&potential_locked_object, lp);
    return 
        (lp_lock[lp*CACHE_LINE_SIZE/4]==0) &&  
        (__sync_bool_compare_and_swap(&lp_lock[lp*CACHE_LINE_SIZE/4], 0, tid+1));
}


static inline unsigned int unlock(unsigned int lp, unsigned int tid){ 
    unsigned int res = 0;

    return res || __sync_bool_compare_and_swap(&lp_lock[lp*CACHE_LINE_SIZE/4], tid+1, 0); 
}

#endif