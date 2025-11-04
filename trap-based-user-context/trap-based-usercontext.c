/*
* 
* This is free software; you can redistribute it and/or modify it under the
* terms of the GNU General Public License as published by the Free Software
* Foundation; either version 3 of the License, or (at your option) any later
* version.
* 
* This module is distributed in the hope that it will be useful, but WITHOUT ANY
* WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR
* A PARTICULAR PURPOSE. See the GNU General Public License for more details.
* 
* @file mod.c 
* @brief This is a source file for the Linux Kernel Module which implements
*       a trap-based coxtext switch among new threads of a new kind  
*       the module does not account for vectorized registers in order to save/restore
*       the context of a thread
*
* @author Francesco Quaglia
*
* @date November 27, 2021
*/




#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/version.h>  
#include <linux/sched.h>
#include <linux/syscalls.h> 

#include <linux/sched/signal.h>

#include <asm/trace/fpu.h>

#include <asm/irq_regs.h>
#include <asm/fpu/types.h>
#include <asm/fpu/xstate.h>
#include <asm/fpu/api.h>
#include <asm/apic.h>

#include <linux/kprobes.h>
#include <linux/tracepoint.h>

#include <linux/static_call.h>

#include <linux/kallsyms.h>
#include <linux/syscalls.h>

#include <trap_based_usercontext.h>
#include <syscall_table_patcher.h>
#include <idt_patcher.h>

#include <pte_entry_switcher.h>

#define TRACE_LEVEL HIGH

#define CHECK   3
#define WARNING 2
#define HIGH    1

#define TRACE(x, ...) do{if(TRACE_LEVEL >= x)trace_printk(__VA_ARGS__);}while(0)


static inline int kernel_address(void* addr){
    unsigned long long tmp = (unsigned long long)addr;
    return tmp >= 0xffff000000000000 && tmp <= 0xffffffffffffffff;
}
    
    
extern unsigned long (*hacked_kln)(const char *name);
void (*save_fpregs_to_fpstate)(struct fpu *fpu);
void (*restore_fpregs_from_fpstate)(struct fpstate *fpstate, u64 mask);

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 6, 0)
void (*apic_eoi_func)(void);
u32 (*apic_read_func)(u32 reg);
#endif
    
#define STD_CONTEXT 0
#define NEW_CONTEXT 1


typedef struct __percpu_userthread_context_data{
    struct task_struct *bound_task;
    struct fpu *fpu_ptr[2];
    struct pt_regs context[2];
    int context_type;
}percpu_userthread_context_data_t;


void flush_cpu_regs(percpu_userthread_context_data_t *last_context_ptr, struct pt_regs *regs, const char*, unsigned int);

DEFINE_PER_CPU(percpu_userthread_context_data_t, last_context);
DEFINE_PER_CPU(struct cpumask, cpumask);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Romolo Marotta <romolo.marotta@gmail.com>, Francesco Quaglia <francesco.quaglia@uniroma2.it>");
MODULE_DESCRIPTION("trap-based user-context switch");

#define MODNAME "trap-based-user-context"



#if LINUX_VERSION_CODE >= KERNEL_VERSION(4,17,0)
__SYSCALL_DEFINEx(2, _new_thread_context, unsigned long, ip, unsigned long, stack)
#else
asmlinkage long sys_new_thread_context(unsigned long ip, unsigned long stack)
#endif
{
    percpu_userthread_context_data_t *last_context_ptr;
    int  res = -1, cpu;
    printk("[sys_new_thread_context] ip %lx stack %lx\n", ip, stack);


    if(!try_module_get(THIS_MODULE)) {
        res = -2;
        printk("%s: cannot install a new thread-context due to concurrent module unloading\n", MODNAME);
        return res;
    }
    
    cpu = get_cpu();
    printk("%s: >>> entered sys_new_thread_context on CPU %d (pid=%d)\n", MODNAME, cpu, current->pid);
    last_context_ptr = per_cpu_ptr(&last_context, cpu);

    /// exit if this cpu already has a task bound to it
	if(last_context_ptr->bound_task) goto out;    

    printk("%s: zeroing fpu_ptr[0] and fpu_ptr[1]\n", MODNAME);
    memset(last_context_ptr->fpu_ptr[0], 0, sizeof(struct fpu));
    memset(last_context_ptr->fpu_ptr[1], 0, sizeof(struct fpu));
    
    /// set the standard active context type
    last_context_ptr->context_type       = STD_CONTEXT;
    last_context_ptr->bound_task  = current; /// bind current as the context bound task
    last_context_ptr->context[NEW_CONTEXT].ip = ip;//rip setup for user space return
    last_context_ptr->context[NEW_CONTEXT].sp = stack;//rsp setup for user space returper_cpu_fpu_context_ptrn
    last_context_ptr->context[NEW_CONTEXT].ss = 0x2bU;//ss setup for user space return
    last_context_ptr->context[NEW_CONTEXT].cs = 0x33U;//cs setup for user space return
    last_context_ptr->context[NEW_CONTEXT].flags = 0x200U;//flags setup for user space return
    
    printk("%s: per_cpu_ptr(&last_context, %d) = %px, bound task=%px\n", 
        MODNAME, cpu, last_context_ptr, last_context_ptr->bound_task);


    printk("%s: context[NEW_CONTEXT] => ip=%#lx sp=%#lx ss=%#lx cs=%#lx flags=%#lx\n", 
        MODNAME, 
        last_context_ptr->context[NEW_CONTEXT].ip, 
        last_context_ptr->context[NEW_CONTEXT].sp, 
        last_context_ptr->context[NEW_CONTEXT].ss, 
        last_context_ptr->context[NEW_CONTEXT].cs, 
        last_context_ptr->context[NEW_CONTEXT].flags);


    /// setup fpu state pointer fields for both contexts
    last_context_ptr->fpu_ptr[0]->fpstate = &last_context_ptr->fpu_ptr[0]->__fpstate;
    last_context_ptr->fpu_ptr[1]->fpstate = &last_context_ptr->fpu_ptr[1]->__fpstate;

    printk("%s: FPU fpstate pointers: fp0=%px fp1=%px\n", 
        MODNAME, 
        last_context_ptr->fpu_ptr[0]->fpstate, 
        last_context_ptr->fpu_ptr[1]->fpstate);

    /// save current fpu registers to both contexts
    save_fpregs_to_fpstate(last_context_ptr->fpu_ptr[0]);
    save_fpregs_to_fpstate(last_context_ptr->fpu_ptr[1]);

    res = 0;


  out:
    put_cpu();
    module_put(THIS_MODULE);
    printk("%s: <<< exit sys_new_thread_context (CPU %d) res=%d\n", MODNAME, cpu, res);
    if(res == -2) printk("%s: cannot install a new thread-context because on core %d to concurrent module unloading\n", MODNAME, cpu);
    else          printk("%s: new thread context setup on cpu %d\n",MODNAME, cpu);
    return res;
}



#define __SYSCALL_DEFINE0(sname)                      \
    static long __do_sys_##sname(const struct pt_regs *__unused);   \
    __X64_SYS_STUB0(sname)                      \
    __IA32_SYS_STUB0(sname)                     \
    static long __do_sys_##sname(const struct pt_regs *__unused)



#if LINUX_VERSION_CODE >= KERNEL_VERSION(4,17,0)
__SYSCALL_DEFINE0(destroy_thread_context)
#else
asmlinkage long sys_destroy_thread_context()
#endif
{
    percpu_userthread_context_data_t *last_context_ptr;
    int  res = -1, cpu;
	
    if(!try_module_get(THIS_MODULE)) {
        printk("%s: cannot destroy a thread-context due to concurrent module unloading\n", MODNAME);
        return res;
    }
    
    cpu = get_cpu();
    ///get pointer to last context of this cpu
    last_context_ptr = per_cpu_ptr(&last_context, cpu);
    
    res = 0;
    /// reset bound task
	last_context_ptr->bound_task = NULL;

	
    put_cpu();
    module_put(THIS_MODULE);
    if(res == -1) printk("%s: cannot destroy a thread-context because none is installed on cpu %d\n", MODNAME, cpu);
    else          printk("%s: new thread context on cpu %d destroyed\n",MODNAME, cpu);

    return res; 
}


#if LINUX_VERSION_CODE >= KERNEL_VERSION(4,17,0)
__SYSCALL_DEFINE0(change_context)
#else
asmlinkage long sys_change_context()
#endif
{
    percpu_userthread_context_data_t *last_context_ptr;
    struct pt_regs *regs;
    int  res = -1, cpu;
	
    cpu = get_cpu();
    last_context_ptr = per_cpu_ptr(&last_context, cpu);

    trace_printk("last_context_ptr=%px\n", last_context_ptr);        

    
    if(last_context_ptr->bound_task == NULL){
        trace_printk("WARNING: change_context_sys without bound pid\n");        
    }
    if(current != last_context_ptr->bound_task){
        trace_printk("WARNING: change_context_sys without context\n");                
    }
    //goto trick;


    /// retrieve current task's register state
    regs = task_pt_regs(current);
    trace_printk("regs=%px\n", regs);        

    
    if(!regs){
        trace_printk("WARNING: task_switch handler got a NULL pt_regs\n");
        goto out;                             // ipi delivered to a kernel thread /* TODO set flags for context change on reschedule */    
    }

    /// sanity check: ensure current cpu is in user mode (not kernel)
    if(!user_mode(regs)){
        trace_printk("WARNING: task_switch handler got a non-user pt_regs\n");
        goto out;
    }    
    /// if current task has no memory descriptor (e.g., kernel thread)
    if(current->mm == NULL){
      trace_printk("WARNING2: delivered to a kernel thread (this should be dead code) %d vs %d but in kernel mode\n", current->pid, last_context_ptr->bound_task->pid);
      goto out;                             // ipi delivered to a kernel thread /* TODO set flags for context change on reschedule */
    }
    /// if currently handling an interrupt (in kernel mode), avoid flushing
    if(get_irq_regs() != NULL){
      trace_printk("2 delivered to correct pid but in kernel mode %d vs %d but in kernel mode %d\n" ,current->pid, last_context_ptr->bound_task->pid, !user_mode(regs));
      goto out;                         // ipi delivered to the correct thread but it was in kernel mode /* TODO set flags for context change on reschedule */
    }

    /* Debug dump BEFORE copying: ip/sp values currently in pt_regs */
    trace_printk("change_context: BEFORE flush pid=%d ip=%lx sp=%lx\n",
                 current->pid,
                 (unsigned long)last_context_ptr->context[last_context_ptr->context_type].ip,
                 (unsigned long)last_context_ptr->context[last_context_ptr->context_type].sp);
    
    flush_cpu_regs(last_context_ptr, regs, "SYS", 1);

    trace_printk("change_context: AFTER flush pid=%d ip=%lx sp=%lx\n",
                 current->pid,
                 (unsigned long)last_context_ptr->context[last_context_ptr->context_type].ip,
                 (unsigned long)last_context_ptr->context[last_context_ptr->context_type].sp);
    res = 0;
	
  out:
    res = 0;
    put_cpu();
    return res; 
  trick:
    put_cpu();
    return res;
    
}



#if LINUX_VERSION_CODE >= KERNEL_VERSION(4,17,0)
__SYSCALL_DEFINEx(1, _send_ipi, int, cpu){
#else
asmlinkage long sys_send_ipi(int cpu){
#endif
    long res = -1; 
    int i, num_cpus = num_online_cpus();
    percpu_userthread_context_data_t *last_context_ptr;
    struct cpumask *dstp;

    cpu = get_cpu();

    trace_printk("[sys_send_ipi] ENTER on CPU %d , online_cpus=%d\n",
                 cpu, num_cpus);


    /// retrieve ptr to current cpu mask and clear it
    dstp = per_cpu_ptr(&cpumask, cpu);
    cpumask_clear(dstp);

    trace_printk("online cpus %d \n", num_cpus);

    
    for (i = 0; i < num_cpus; i++) {
        last_context_ptr = per_cpu_ptr(&last_context, i);
        if (!last_context_ptr) {
            trace_printk("[sys_send_ipi] CPU %d: NULL last_context_ptr (skipping)\n", i);
            continue;
        }
        if (last_context_ptr->bound_task == NULL) {
            trace_printk("[sys_send_ipi] CPU %d: no bound_task (skipping)\n", i);
            continue;
        }
        trace_printk("[sys_send_ipi] CPU %d: has bound_task=%px context_type=%lu\n",
                     i, last_context_ptr->bound_task, last_context_ptr->context_type);

        if (last_context_ptr->context_type == NEW_CONTEXT) {
            trace_printk("[sys_send_ipi] CPU %d: NEW_CONTEXT found — aborting send\n", i);
            res = -2;
            goto out;
        }
        cpumask_set_cpu(i, dstp);
        trace_printk("[sys_send_ipi] CPU %d added to destination mask\n", i);
    }
    trace_printk("[sys_send_ipi] Sending IPI (vector 0xff) to mask (excluding self=%d)\n", cpu);
    apic->send_IPI_mask_allbutself(dstp, 0xff);
    trace_printk("[sys_send_ipi] IPI send complete from CPU %d\n", cpu);
    last_context_ptr = per_cpu_ptr(&last_context, cpu);
    if(last_context_ptr->bound_task != NULL) {
        trace_printk("[sys_send_ipi] Sending SIGUSR1 to bound task %px on CPU %d\n",
                     last_context_ptr->bound_task, cpu);
        send_sig_info(SIGUSR1, SEND_SIG_NOINFO , last_context_ptr->bound_task);
    }
  
    res = 0;
  out:
    put_cpu();
    trace_printk("[sys_send_ipi] EXIT on CPU %d with res=%ld\n", cpu, res);
    return res;
}


#if LINUX_VERSION_CODE >= KERNEL_VERSION(4,17,0)
void* sys_new_thread_context     = __x64_sys_new_thread_context;
void* sys_destroy_thread_context = __x64_sys_destroy_thread_context;
void* sys_send_ipi               = __x64_sys_send_ipi;
void* sys_change_context         = __x64_sys_change_context;
#else
#endif


void flush_cpu_regs(percpu_userthread_context_data_t *last_context_ptr, struct pt_regs *regs, const char* origin, unsigned int from_ipi){
    int cur_context, new_context;
    struct pt_regs *cur_context_ptr, *new_context_ptr;
    struct fpu *fpu[2];
    fpu[0] = last_context_ptr->fpu_ptr[0];
    fpu[1] = last_context_ptr->fpu_ptr[1];

    cur_context = last_context_ptr->context_type;
    new_context = !cur_context;
    if(cur_context == STD_CONTEXT)
        TRACE(CHECK, "%s changing context @%d from STD_CONTEXT (%d) to NEW_CONTEXT (%d)\n", origin, smp_processor_id(), cur_context, new_context);
    else
        TRACE(CHECK, "%s changing context @%d from NEW_CONTEXT (%d) to STD_CONTEXT (%d)\n", origin, smp_processor_id(), cur_context, new_context);
    
    
    cur_context_ptr = &last_context_ptr->context[cur_context];
    new_context_ptr = &last_context_ptr->context[new_context];
    
    ///save regs into current context and do the context switch
    memcpy((void*)cur_context_ptr,   (void*) regs,                 sizeof(struct pt_regs));
    memcpy((void*)regs,              (void*) new_context_ptr,      sizeof(struct pt_regs));
    
    if(from_ipi)
    {
        save_fpregs_to_fpstate(fpu[cur_context]);
        restore_fpregs_from_fpstate(fpu[new_context]->fpstate, XFEATURE_MASK_FPSTATE);
    }
    else{
        
        kernel_fpu_begin();
        memcpy(fpu[cur_context], &current->thread.fpu, sizeof(struct fpu)); // get snapshot from current
        fpu[cur_context]->fpstate = &(fpu[cur_context]->__fpstate); // fix fpstate pointer
        memcpy(&current->thread.fpu.__fpstate, &fpu[new_context]->__fpstate, sizeof(struct fpstate)); // overwrite fpu on current
        // this should trigger fpu saving on current
        // copy from there
        kernel_fpu_end();
    }
    
    last_context_ptr->context_type = new_context;

    TRACE(CHECK, "changing context @%d completed %d\n", smp_processor_id(), last_context_ptr->context_type);

}

void usercontext_switch_handler_2(struct pt_regs *regs) {
    int cpu;

    /* Disable preemption and get current CPU */
    cpu = get_cpu();

    /* Trace the reception of an IPI */
    trace_printk("Safe IPI handler triggered on CPU %d\n", cpu);
    trace_printk("Received ipi @ %d\n", cpu);

    /* Acknowledge the IPI if needed (depends on your APIC implementation) */
#if LINUX_VERSION_CODE <= KERNEL_VERSION(6, 5, 0)
    ack_APIC_irq();       /* older kernels */
#else
    //apic_eoi_func();      /* newer kernels */
    //apic->write(APIC_EOI, APIC_EOI_ACK);
    apic->eoi();
#endif

    /* Release CPU and re-enable preemption */
    put_cpu();

    /* Return safely */
    return;
}


void usercontext_switch_handler(struct pt_regs *regs){
    int cpu;
    int from_ipi = 0;
    u32 apic_val = 0;
    struct pt_regs *old_regs;
    percpu_userthread_context_data_t *last_context_ptr;
    
    cpu = get_cpu();
    
    trace_printk("Received ipi @ %d\n", cpu);

#if LINUX_VERSION_CODE <= KERNEL_VERSION(6, 5, 0)
    apic_val = apic_read(APIC_ISR + ((0xff & ~0x1f) >> 1));
#else
    apic_val = apic->read(APIC_ISR + ((0xff & ~0x1f) >> 1));
#endif
    from_ipi = apic_val & (1 << (0xff & 0x1f)); 
    from_ipi = from_ipi != 0;   
    if(from_ipi){ 
#if LINUX_VERSION_CODE <= KERNEL_VERSION(6, 5, 0)
        ack_APIC_irq();
#else
        apic->eoi();
        //apic->write(APIC_EOI, APIC_EOI_ACK);
#endif
        TRACE(CHECK, "Received ipi @ %d\n", cpu);
    }

    old_regs = set_irq_regs(regs);

    last_context_ptr = per_cpu_ptr(&last_context, cpu);


    if(from_ipi && regs->r11 == regs->r10 && regs->r11 == MAGIC_NUM){
        TRACE(CHECK, "%s: WARNING: r11 and r10 match the magin number, but the local apic got an ipi 0xff r11 %lu r10 %lu m %lu\n", MODNAME, regs->r11, regs->r10, MAGIC_NUM);
    }

    if(!last_context_ptr->bound_task){
        TRACE(CHECK, "%s: no task is bound to this cpu\n",MODNAME);
        goto out;
    }
    if(from_ipi && last_context_ptr->context_type == NEW_CONTEXT) {
        TRACE(CHECK, "%s: got IPI but target thread is alredy in NEW_CONTEXT\n",MODNAME);
        goto out;
    }

    if(current != last_context_ptr->bound_task) {
        TRACE(CHECK, "%s: delivered to a different pid %d vs %d\n",MODNAME, current->pid, last_context_ptr->bound_task->pid);
        goto postponed; 	// ipi delivered to another pid // TODO set flags for context change on reschedule 
    }
    
    if(current->mm == NULL){
        TRACE(CHECK, "%s: WARNING: delivered to a kernel thread (this should be dead code) %d vs %d but in kernel mode\n",MODNAME, current->pid, last_context_ptr->bound_task->pid);
        goto postponed; 							// ipi delivered to a kernel thread // TODO set flags for context change on reschedule 
    }
    if(old_regs != NULL){
        TRACE(CHECK, "%s: delivered to correct pid but in kernel mode %d vs %d but in kernel mode %d\n",MODNAME ,current->pid, last_context_ptr->bound_task->pid, !user_mode(regs));
        goto postponed; 						// ipi delivered to the correct thread but it was in kernel mode // TODO set flags for context change on reschedule 
    }
    if(!user_mode(regs)){
        TRACE(CHECK, "%s: delivered to correct pid but in kernel mode2 %d vs %d but in kernel mode %d\n",MODNAME ,current->pid, last_context_ptr->bound_task->pid, !user_mode(regs));
        goto postponed; 						// ipi delivered to the correct thread but it was in kernel mode // TODO set flags for context change on reschedule 
    }
    
    
    if(from_ipi)
        flush_cpu_regs(last_context_ptr, regs, "IPI", 1);
    else
        flush_cpu_regs(last_context_ptr, regs, "INT", 1);
    
    
  out:
    set_irq_regs(old_regs);
    put_cpu();  
    return;

  postponed:
    send_sig_info(SIGUSR1, SEND_SIG_NOINFO , last_context_ptr->bound_task);
    goto out;
        
}


#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,9,0)

extern unsigned long _syscall_table;



void post_syscall (struct kprobe *kp, struct pt_regs *regs, unsigned long flags){ 
    

    unsigned long *p = (unsigned long *)_syscall_table;
    struct pt_regs *user_regs = (struct pt_regs *)regs->di; // rdi = &saved_user_regs
    unsigned int nr;
    long ret = 0;

    // Validate syscall number range
    if (regs->si >= NUM_SYSCALLS)
        return;

    nr = (unsigned int)regs->si;
    regs->ax = p[nr];
    regs->orig_ax = p[nr];

    unsigned long arg1 = user_regs->di;  // user-space rdi (1st arg)
    unsigned long arg2 = user_regs->si;  // user-space rsi (2nd arg)

    printk("Dispatching syscall #%u (table[%u]=%px)\n", 
       nr, nr, p[nr]);
    printk(" args: user_rdi=%lx user_rsi=%lx regs->di=%lx regs->si=%lx orig_rax=%px (rax=%px)\n",
       arg1, arg2, regs->di, regs->si, regs->orig_ax, regs->ax);

    switch (nr) {

        case 134: // sys_change_context
            printk("sys_change_context()\n");
            printk("BEFORE SYS CHANGE CONTEXT (user_regs)=%px ip=%px sp=%px \t (regs)=%px ip=%px sp=%px \n", 
                user_regs, user_regs->ip, user_regs->sp ,regs, regs->ip, regs->sp);
            ret = __x64_sys_change_context(user_regs);
            printk("AFTER SYS CHANGE CONTEXT(user_regs)=%px ip=%px sp=%px \t (regs)=%px ip=%px sp=%px \n", 
                user_regs, user_regs->ip, user_regs->sp ,regs, regs->ip, regs->sp);
            break;

        case 156: // sys_new_thread_context
            printk("sys_new_thread_context(ip=%lx, sp=%lx)\n", arg1, arg2);
            ret = __x64_sys_new_thread_context(user_regs);
            printk("sys sys_new_thread_context return value %ld (user_regs->rax=%lx) (regs->ax=%lx) \n", ret, user_regs->ax, regs->ax);
            break;

        case 174: // sys_destroy_thread_context
            printk("sys_destroy_thread_context()\n");
            ret = __x64_sys_destroy_thread_context(user_regs);
            break;

        case 177: // sys_send_ipi
        {
            int cpu = user_regs->di;
            printk("sys_send_ipi(from cpu=%d) \n", cpu);
            ret = __x64_sys_send_ipi(user_regs);
            break;
        }
        case 178: // sys_pte_entry_switch
        {
            int cpu = user_regs->di;
            printk("sys_pte_entry_switch(address=%d) \n", user_regs->di);
            ret = wrap_sys_pte_entry_switch(user_regs);
            break;
        }

        default:
            // Unknown syscall — nothing to do
            printk("Unhandled syscall number: %u\n", nr);
            return;
    }  

    // Store syscall return value
    user_regs->ax = ret;
    regs->ax = ret;


}

static struct kprobe kp_x64_sys_call = { 
    .post_handler     = post_syscall,
    .symbol_name = "__x64_sys_ni_syscall" };
    //.symbol_name = "x64_sys_call" };
#endif


struct hrtimer hr_timer;
ktime_t ktime_interval;
static enum hrtimer_restart hrtimer_callback( struct hrtimer *timer ){

        return HRTIMER_NORESTART;
}

static __init int irq_based_usercontext_switch_init(void) {
    percpu_userthread_context_data_t *last_context_ptr;
    int num_cpus = num_online_cpus();
    int i = 0;

/*
    ktime_interval = ktime_set( 0, 2*1000*1000*1000 );
    hrtimer_init(&hr_timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
    hr_timer.function = &hrtimer_callback;
    hrtimer_start(&hr_timer, ktime_interval, HRTIMER_MODE_REL);
*/
    
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,9,0)

    printk("%s: installing x64_sys_call probe\n", MODNAME);
    if (register_kprobe(&kp_x64_sys_call)) {
            printk(KERN_ERR "%s: cannot register kprobe for x64_sys_call\n", MODNAME);
            return -1;
    }
#endif
    

    /// These functions handle saving/restoring floating point state (FPU/AVX/SSE/etc.)
    save_fpregs_to_fpstate = (void*) hacked_kln("save_fpregs_to_fpstate");
    if(!save_fpregs_to_fpstate){
        printk("%s: save_fpregs_to_fpstate not found\n", MODNAME);
        return -1;
    }
    restore_fpregs_from_fpstate = (void*) hacked_kln("restore_fpregs_from_fpstate");
    if(!restore_fpregs_from_fpstate){
        printk("%s: restore_fpregs_from_fpstate not found\n", MODNAME);
        return -1;
    }
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 6, 0)
    apic_eoi_func = (void*) hacked_kln("__SCK__apic_call_eoi");
    if(!apic_eoi_func){
        printk("%s: __SCK__apic_call_eoi not found\n", MODNAME);
        return -1;
    }

    apic_read_func = (void*) hacked_kln("__SCT__apic_call_read");
    if(!apic_read_func){
        printk("%s: __SCT__apic_call_read not found\n", MODNAME);
        return -1;
    }
#endif


    
    /// Install custom system calls for managing user-space thread contexts.
    /// These are experimental and should eventually be moved to IOCTL or sysfs.
    install_syscall("sys_change_context", sys_change_context);                  /// Change currently running user context
    install_syscall("sys_new_thread_context", sys_new_thread_context);          /// // Allocate a new user-thread context
    install_syscall("sys_destroy_thread_context", sys_destroy_thread_context);  /// Destroy an existing context
    install_syscall("sys_send_ipi", sys_send_ipi);                              /// Send IPI
	/// install a custom ISR for handling user-level context switching
    install_isr(usercontext_switch_handler);

    printk("%s: Number of cpus context:%d\n", MODNAME, num_cpus);
    
    /// Allocate and initialize per-CPU state for saving two FPU contexts per core
    for (i = 0; i < num_cpus; i++) {
		last_context_ptr = per_cpu_ptr(&last_context, i);
		memset(last_context_ptr, 0, sizeof(percpu_userthread_context_data_t));
        /// Allocate two pages for saving floating-point state
        last_context_ptr->fpu_ptr[0] = (struct fpu*)__get_free_pages(GFP_KERNEL, 1);
        last_context_ptr->fpu_ptr[1] = (struct fpu*)__get_free_pages(GFP_KERNEL, 1);
        memset(last_context_ptr->fpu_ptr[0], 0, sizeof(struct fpu));
        memset(last_context_ptr->fpu_ptr[1], 0, sizeof(struct fpu));
	}
    printk("%s: Initialization completed\n", MODNAME);
    
    return 0;
}

void __exit irq_based_usercontext_switch_exit(void) {
    percpu_userthread_context_data_t *last_context_ptr;
    int num_cpus = num_online_cpus();
    int i = 0;

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6,9,0)
    printk("%s: Unregister kprobe\n", MODNAME);
    unregister_kprobe(&kp_x64_sys_call);
#endif


    //hrtimer_cancel(&hr_timer);
    uninstall_syscall("sys_new_thread_context");
    uninstall_syscall("sys_destroy_thread_context");
    uninstall_syscall("sys_send_ipi");
    uninstall_syscall("sys_change_context");
    uninstall_isr();

    printk("%s: Finalization completed\n", MODNAME);
    for (i = 0; i < num_cpus; i++) {
		last_context_ptr = per_cpu_ptr(&last_context, i);
        free_pages((unsigned long long)last_context_ptr->fpu_ptr[0], 1);
        free_pages((unsigned long long)last_context_ptr->fpu_ptr[1], 1);
    }
}

module_init(irq_based_usercontext_switch_init);
module_exit(irq_based_usercontext_switch_exit);

