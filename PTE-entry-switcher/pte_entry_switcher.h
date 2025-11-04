#ifndef __PTE_ENTRY_SWITCHER_H__
#define __PTE_ENTRY_SWITCHER_H__

#ifdef __KERNEL__

extern long wrap_sys_pte_entry_switch(struct pt_regs *regs);
#else
#endif

#endif