#define _GNU_SOURCE

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <stdatomic.h>
#include <sched.h>

#include <pthread.h>

#include "lp_lock.h"
#include "state_swapping.h"
#include "list.h"
#include <trap_based_usercontext.h>
#include <idt_patcher.h>
#include <syscall_table_patcher.h>

#define PERIOD_SIGNAL_S 2
#define MAX_LPs	4096
#define UNDEFINED_LP (MAX_LPs + 1)


volatile unsigned int ready_wt = 0;

volatile unsigned int lp_inizialized = 0;
__thread unsigned int current_lp = 0;
__thread unsigned int current_cpu;
__thread unsigned int tid;

volatile unsigned int *lp_lock;
__thread volatile unsigned int potential_locked_object  = UNDEFINED_LP; /// index of the lp locked in normal context

state_swapping_struct * volatile state_swap_ptr;

__thread simtime_t commit_horizon_to_save;
__thread state_swapping_struct *private_swapping_struct;
__thread volatile unsigned int from_signal = 0;
pthread_t ipi_tid; 
volatile unsigned int end_ipi = 0;

int num_numa_nodes = 1;

atomic_int keep_running = ATOMIC_VAR_INIT(1);


typedef struct LP_state {

	unsigned int lid;
	int_list_t values;
} state;


state **LPS = NULL;

void LPs_metada_init(unsigned long nprocesses) {
	unsigned int i;
	int lp_lock_ret;
	
	LPS = malloc(sizeof(void*) * nprocesses);
	lp_lock_ret =  posix_memalign((void **)&lp_lock, CACHE_LINE_SIZE, nprocesses * CACHE_LINE_SIZE); //  malloc(lps_num * CACHE_LINE_SIZE);
			
	if(LPS == NULL || lp_lock_ret == 1){
		printf("Out of memory in %s:%d\n", __FILE__, __LINE__);
		abort();
	}
	
	for (i = 0; i < nprocesses; i++) {
		lp_lock[i*(CACHE_LINE_SIZE/4)] = 0;
		LPS[i] = malloc(sizeof(state));
		LPS[i]->lid 					= i;
		int_list_init(&LPS[i]->values, 1);

	}
	

}



void set_affinity(unsigned int tid){
	unsigned int cpu_per_node;
	cpu_set_t mask;
	cpu_per_node = N_CPU/num_numa_nodes;
	
	
	current_cpu = ((tid % num_numa_nodes) * cpu_per_node + (tid/((unsigned int)num_numa_nodes)))%N_CPU;
	
	CPU_ZERO(&mask);

	int err = pthread_setaffinity_np(pthread_self(), sizeof(cpu_set_t), &mask);
	if(err < 0) {
		printf("Unable to set CPU affinity: %s\n", strerror(errno));
		exit(-1);
	}
	
}


void init_state_swapping_struct(state_swapping_struct *sw_struct, unsigned long nprocesses){
    unsigned int i;
	sw_struct->reference_gvt = 0.0;
	for(i=0; i<nprocesses;i++) reset_bit(sw_struct->lp_bitmap, i);

	sw_struct->counter_lp = nprocesses-1;
	sw_struct->state_swap_flag = 0;

	sw_struct->printed = 0;

	sw_struct->worker_threads_in = 0;
	sw_struct->worker_threads_out = 0;

	sw_struct->first_enter_ts = 0;
	sw_struct->last_enter_ts  = 0;
	sw_struct->first_exit_ts  = 0;
	sw_struct->last_exit_ts   = 0;
    
    sw_struct->avg_ts         = 0;

	sw_struct->csr_trigger_ts = 0;
}

/**
 * This method allocates a new structure for the state swapping routine
 * and fills the various fields
 * 
 * @return A state_swapping_struct pointer
 */
state_swapping_struct *alloc_state_swapping_struct(unsigned long nprocesses) {

	state_swapping_struct *sw_struct = (state_swapping_struct *) malloc(sizeof(state_swapping_struct));

	sw_struct->lp_bitmap = allocate_bitmap(nprocesses);
	init_state_swapping_struct(sw_struct, nprocesses);
	sw_struct->counter_lp = nprocesses-1;

	return sw_struct;
}



/**
 * This method arms a signal and calls and alarm until the state_swap_flag has been set
 * 
 */
void* signal_state_swapping(void *args) {

    (void)args;
    unsigned long interval = PERIOD_SIGNAL_S * 1000 * 1000;
    unsigned long steps = 8;
	cpu_set_t mask;
	CPU_ZERO(&mask);
	CPU_SET(0, &mask);
	int err = pthread_setaffinity_np(pthread_self(), sizeof(cpu_set_t), &mask);
    if(err){
    	printf("Error: cannot set addinit of thread %d \n", err);
    	exit(1);
    }
	
    sleep(5);

    while (atomic_load(&keep_running)) {
        for (unsigned int i = 0; i < steps; i++) {
            usleep(interval / steps);
        }

        if (!atomic_load(&keep_running))
            break;

        if (!state_swap_ptr->csr_trigger_ts && !state_swap_ptr->state_swap_flag) {
            //clock_timer_start(state_swap_ptr->csr_trigger_ts); // stub
            __sync_synchronize();

            printf("%p send_ipi_to_all SEND entered %d remaining %d\n",
                   state_swap_ptr,
                   state_swap_ptr->worker_threads_in,
                   state_swap_ptr->worker_threads_in - state_swap_ptr->worker_threads_out);

            sys_send_ipi(0);
        } else {
            printf("%p send_ipi_to_all MISSED entered %d remaining %d\n",
                   state_swap_ptr,
                   state_swap_ptr->worker_threads_in,
                   state_swap_ptr->worker_threads_in - state_swap_ptr->worker_threads_out);
        }
    }

    __sync_bool_compare_and_swap(&end_ipi, 0, 1);


	
    return NULL;
}


int main(int argc, const char* argv[]) {

	if (argc < 3) {
        fprintf(stderr, "Usage: %s <n_threads> <n_lps>\n", argv[0]);
        return 1;
    }

    char *endptr;
    errno = 0;
    unsigned int i;

    unsigned long n_threads = strtoul(argv[1], &endptr, 10);
    if (errno != 0 || *endptr != '\0' || n_threads == 0) {
        fprintf(stderr, "Error: invalid number of threads '%s'\n", argv[1]);
        return 1;
    }

    unsigned long n_lps = strtoul(argv[2], &endptr, 10);
    if (errno != 0 || *endptr != '\0' || n_lps == 0) {
        fprintf(stderr, "Error: invalid number of LPs '%s'\n", argv[2]);
        return 1;
    }

    printf("Number of threads: %lu\n", n_threads);
    printf("Number of LPs: %lu\n", n_lps);

    LPs_metada_init(n_threads);

    //TODO create n_threads
    //if tid == 0 do 
    state_swap_ptr = alloc_state_swapping_struct(n_lps);
    //pthread_create(&ipi_tid, NULL, signal_state_swapping, NULL);


    //wait all threads to end the init phase to start togheter	
	// Set the CPU affinity
	//__sync_fetch_and_add(&ready_wt, 1);
	//while(ready_wt<n_threads) usleep(500);

	while(lp_inizialized < n_lps){
		//if(tid != 0) continue;
		current_lp = __sync_fetch_and_add(&lp_inizialized, 1);
		if(current_lp >=  n_lps) continue;
		LPS[current_lp]->lid = current_lp;
		//setup list for each LP
		for (i=0; i <  INT_LIST_CAPACITY(&LPS[current_lp]->values); i++)
			int_list_append(&LPS[current_lp]->values, i+current_lp);
		INT_LIST_PRINT(&LPS[current_lp]->values);
	}

	set_affinity(tid); //tid is to be initalized yet


    //pthread_join(ipi_tid, NULL);


	return 0;
}