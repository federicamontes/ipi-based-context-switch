#define _GNU_SOURCE

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <stdatomic.h>
#include <sched.h>
#include <signal.h>
#include <sys/syscall.h>
#include <pthread.h>


#include <trap_based_usercontext.h>
#include <idt_patcher.h>
#include <syscall_table_patcher.h>


#define PAGE_SIZE (4096)
#define STACK_SIZE (PAGE_SIZE<<3)

static int n_threads;
pthread_t *threads;
pthread_barrier_t start_barrier;


__thread unsigned int signal_received = 0;
__thread volatile unsigned int from_signal = 0;



void pin_to_cpu(int cpu) {
    cpu_set_t mask;
    CPU_ZERO(&mask);
    CPU_SET(cpu, &mask);
    int err = pthread_setaffinity_np(pthread_self(), sizeof(mask), &mask);
    if (err != 0) {
        errno = err;
        perror("pthread_setaffinity_np");
        exit(1);
    }
}

void csr_routine(void);

/* portable gettid */
static pid_t gettid_wrap(void) {
    return (pid_t)syscall(SYS_gettid);
}

/* Install a trivial signal handler that invokes csr_routine() */
static void sigusr1_handler(int signo) {
    (void)signo;

    signal_received+=1;
    from_signal = 1;
    csr_routine();
    from_signal = 0;
    printf("signal received %d\n", signal_received);
}




// Simplified test init for CSR context
void init_thread_csr_state(void) {
    void *alternate_stack = malloc(STACK_SIZE);
    if (!alternate_stack) {
        perror("malloc");
        exit(1);
    }

    // stack grows downward → pass pointer to top of allocated memory
    void *stack_top = (char *)alternate_stack + STACK_SIZE - 8;

    memset(alternate_stack, 0, STACK_SIZE);

    printf("[init_thread_csr_state] Allocated alternate stack at %p, top=%p\n",
           alternate_stack, stack_top);


    // Ensure syscall number is initialized
    if (init_sys_entry(SYS_ALL_THREAD_CONTEXT_POS) < 0) {
        fprintf(stderr, "sys_new_thread_context syscall not installed\n");
        exit(1);
    }

    // Create the new CSR context
    long res = sys_new_thread_context(csr_routine, stack_top);
    printf("[init_thread_csr_state] Called sys_new_thread_context(csr_routine=%p, stack_top=%p) -> res=%ld\n",
           (void*)csr_routine, stack_top, res);
    if(res == -2){
        printf("It seems that the syscall 'sys_new_thread_context' has not been installed\n");
        exit(1);
    }
    if (res == -1) {
        /* syscall returns negative errno? print strerror of -res if convention holds */
        int e = (int)(-res);
        fprintf(stderr, "sys_new_thread_context failed: res=%ld errno_like=%d (%s)\n",
                res, e, strerror(e));
        exit(1);
    }

    printf("[init_thread_csr_state] sys_new_thread_context succeeded, res=%ld\n", res);

    struct sigaction sa = {0};
    sa.sa_handler = sigusr1_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    if (sigaction(SIGUSR1, &sa, NULL) == -1) {
        perror("sigaction");
        exit(1);
    }
}

void destroy_thread_csr_state(void){
    int res;
    printf("destroy kernel side user-context...");
    res = sys_destroy_thread_context();
    if(res == -2){
        printf("It seems that the syscall 'sys_destroy_thread_context' has not been installed\n");
        exit(1);
    }
    if (res == -1) {
        fprintf(stderr, "sys_destroy_thread_context failed, res=%d\n", res);
        exit(1);
    }
    printf("Destroyed thread context \n");


}


void *worker_thread(void *arg) {

    setvbuf(stdout, NULL, _IONBF, 0);  // disable stdout buffering
    setvbuf(stderr, NULL, _IONBF, 0);  // disable stderr buffering
    long cpu = (long)arg;

    printf("print cpu %ld\n", cpu);

    // Wait for all threads to be created before pinning
    pthread_barrier_wait(&start_barrier);

    // Pin to its dedicated CPU (1..n_threads-1)
    pin_to_cpu(cpu);

    printf("[worker_thread] tid=%d pinned to CPU %ld, setting up CSR context\n",
           gettid_wrap(), cpu);
	init_thread_csr_state();
    



    // Do some dummy work and print if interrupted
    while (1) {
        /* some fake work */
        for (volatile unsigned long i = 0; i < 5000000UL; i++);

        //printf("[worker] tid=%d CPU %ld: doing work\n", gettid_wrap(), cpu);

        
    }


    //destroy_thread_csr_state();


    return NULL;
}


int main(int argc, char **argv) {


    if (argc < 2) {
        fprintf(stderr, "Usage: %s <num_threads>\n", argv[0]);
        exit(1);
    }
    n_threads = atoi(argv[1]);
    if (n_threads < 2) {
        fprintf(stderr, "Need at least 2 threads (1 controller + >=1 worker)\n");
        exit(1);
    }


    threads = calloc(n_threads - 1, sizeof(pthread_t));

    // Init barrier for controller + all workers
    pthread_barrier_init(&start_barrier, NULL, n_threads);

    // Create worker threads pinned to CPUs 1..n_threads-1
    for (long i = 1; i < n_threads; i++) {
        if (pthread_create(&threads[i - 1], NULL, worker_thread, (void*)i) != 0) {
            perror("pthread_create");
            exit(1);
        }
    }

    // Controller waits too, then pins itself to CPU 0
    pthread_barrier_wait(&start_barrier);
    pin_to_cpu(0);

    printf("Controller thread pinned to CPU 0, sending IPIs...\n");

    // Controller loop: broadcast IPI periodically
    long ret;
    while (1) {
        sleep(3);
        printf("[controller] sending IPI to all other CPUs\n");
        ret = sys_send_ipi(0); /* assume '0' means 'all but self' per your syscall */
        if (ret < 0) {
            /* print a helpful message; errno may not be set by your custom syscall wrapper */
            fprintf(stderr, "sys_send_ipi returned %ld\n", ret);
        } else {
            printf("[controller] sys_send_ipi returned %ld\n", ret);
        }
    }

    for (int i = 1; i < n_threads; i++) {
        pthread_join(threads[i-1], NULL);
    }

    pthread_barrier_destroy(&start_barrier);
    free(threads);
    return 0;
}


// This is the routine that will run in the CSR (alternate stack) context
void csr_routine(void) {
begin:
    printf("[csr_routine] tid=%d: entered CSR routine (gettid=%d)\n", gettid_wrap(), gettid_wrap());
    /* Simulate quick CSR work */
    for (volatile int i = 0; i < 1000000; ++i);
    printf("[csr_routine] tid=%d: exiting CSR routine\n", gettid_wrap());

    printf("[csr_routine] sys_change_context \n");
    if(from_signal) return;
    sys_change_context();

    goto begin;
}