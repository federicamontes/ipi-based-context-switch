#ifndef __IDT_PATCHER_H__
#define __IDT_PATCHER_H__

#ifdef __KERNEL__

extern int install_isr(void(*new_isr)(struct pt_regs *regs));
extern int uninstall_isr(void);

#else


#define user_custom_trap() asm volatile("push %%rax; mov $0,%%rax ; int $0xff; pop %%rax":::) 

#endif

#endif
