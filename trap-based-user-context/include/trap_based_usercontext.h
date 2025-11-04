#ifndef __TRAP_BASED_USERCONTEXT_H__
#define __TRAP_BASED_USERCONTEXT_H__

#define SYS_ALL_THREAD_CONTEXT_POS 0
#define SYS_DES_THREAD_CONTEXT_POS 1
#define SYS_SEND_IPI_POS 2
#define SYS_CHANGE_CONTEXT_POS 3

#define SYS_ALL_THREAD_CONTEXT_STR "sys_new_thread_context"
#define SYS_DES_THREAD_CONTEXT_STR "sys_destroy_thread_context"
#define SYS_SEND_IPI_STR 		   "sys_send_ipi"
#define SYS_CHANGE_CONTEXT_STR 	   "sys_change_context"

#define xstr(s) str(s)
#define str(s) #s

#define MAGIC_NUM 0x51B83AE48FC28BD

#ifndef __KERNEL__ 

#include <idt_patcher.h>
#include <syscall_table_patcher.h>

#include <stdio.h>
#include <unistd.h>
#include <sys/syscall.h>

#define change_context() __change_context(MAGIC_NUM)

#define __change_context(X) do{ \
asm volatile("push %%r11;"\
			 "push %%r10;"\
			 "movq $" str(X) ",%%r11;"\
			 "movq $" str(X) ",%%r10;" : : : "%r11", "%r10");\
user_custom_trap();\
asm volatile("pop %%r10;"\
			 "pop %%r11;" : : : "%r11", "%r10");\
}while(0)


static long syscalls[4] = { -1, -1, -1, -1};

static long init_sys_entry(long sys_num){
	FILE *p;
	int res;
	long scn;
	if(sys_num ==  SYS_ALL_THREAD_CONTEXT_POS && syscalls[sys_num] == -1){
		p = fopen("/proc/" PROC_DIR "/" SYS_ALL_THREAD_CONTEXT_STR, "r");
		if(!p) goto fail;
		res = fscanf(p, "%ld", &scn);
		fclose(p);
		if(res == 0 || res == EOF) goto fail;
		printf("SYS_ALL_THREAD_CONTEXT_POS %ld \n", scn);
		syscalls[SYS_ALL_THREAD_CONTEXT_POS] = scn;
	}
	if(sys_num ==  SYS_DES_THREAD_CONTEXT_POS && syscalls[sys_num] == -1){
		p = fopen("/proc/" PROC_DIR "/" SYS_DES_THREAD_CONTEXT_STR, "r");
		if(!p) goto fail;
		res = fscanf(p, "%ld", &scn);
		fclose(p);
		if(res == 0 || res == EOF) goto fail;
		syscalls[SYS_DES_THREAD_CONTEXT_POS] = scn;
	}
	if(sys_num ==  SYS_SEND_IPI_POS && syscalls[sys_num] == -1){
		p = fopen("/proc/" PROC_DIR "/" SYS_SEND_IPI_STR, "r");
		if(!p) goto fail;
		res = fscanf(p, "%ld", &scn);
		fclose(p);
		if(res == 0 || res == EOF) goto fail;
		syscalls[SYS_SEND_IPI_POS] = scn;
	}
	if(sys_num ==  SYS_CHANGE_CONTEXT_POS && syscalls[sys_num] == -1){
		p = fopen("/proc/" PROC_DIR "/" SYS_CHANGE_CONTEXT_STR, "r");
		if(!p) goto fail;
		res = fscanf(p, "%ld", &scn);
		fclose(p);
		if(res == 0 || res == EOF) goto fail;
		printf("SYS_CHANGE_CONTEXT_POS %ld \n", scn);
		syscalls[SYS_CHANGE_CONTEXT_POS] = scn;
	}
	return 0;
  fail:
	return -2;
	
}


static long sys_new_thread_context(void *ip, void *stack){
	int res;
	if(syscalls[SYS_ALL_THREAD_CONTEXT_POS] == -1){
		printf("[sys_new_thread_context] \n");
		res = init_sys_entry(SYS_ALL_THREAD_CONTEXT_POS);
		if(res < 0) return res;
	}
	printf("call sys_new_thread_context at number %d \n", syscalls[SYS_ALL_THREAD_CONTEXT_POS]);
	return syscall(syscalls[SYS_ALL_THREAD_CONTEXT_POS], ip, stack);
}

static long sys_destroy_thread_context(void){
	int res;
	if(syscalls[SYS_DES_THREAD_CONTEXT_POS] == -1){
		res = init_sys_entry(SYS_DES_THREAD_CONTEXT_POS);
		if(res < 0) return res;
	}
	return syscall(syscalls[SYS_DES_THREAD_CONTEXT_POS]);
}

static long sys_send_ipi(int cpu){
	int res;
	if(syscalls[SYS_SEND_IPI_POS] == -1){
		res = init_sys_entry(SYS_SEND_IPI_POS);
		if(res < 0) return res;
	}
	return syscall(syscalls[SYS_SEND_IPI_POS], cpu);
}

static long sys_change_context(void){
	int res;
	if(syscalls[SYS_CHANGE_CONTEXT_POS] == -1){
		res = init_sys_entry(SYS_CHANGE_CONTEXT_POS);
		if(res < 0) return res;
	}
	return syscall(syscalls[SYS_CHANGE_CONTEXT_POS]);
}

#endif

#endif
