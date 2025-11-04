#ifndef __SYSCALL_TABLE_PATCHER_H__
#define __SYSCALL_TABLE_PATCHER_H__

#ifdef __KERNEL__

#define NUM_SYSCALLS 512


extern int install_syscall(char* syscall_name, void* funcp);
extern int uninstall_syscall(char* syscall_name);

#else

#define PROC_DIR "syscall_table_patcher"

#endif

#endif
