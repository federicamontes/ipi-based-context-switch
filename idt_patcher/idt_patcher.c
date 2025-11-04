/*
 * This is free software; 
 * You can redistribute it and/or modify this file under the
 * terms of the GNU General Public License as published by the Free Software
 * Foundation; either version 3 of the License, or (at your option) any later
 * version.
 * 
 * This file is distributed in the hope that it will be useful, but WITHOUT ANY
 * WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR
 * A PARTICULAR PURPOSE. See the GNU General Public License for more details.
 * 
 * You should have received a copy of the GNU General Public License along with
 * this file; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
 * 
 * systable_patcher.c 
 *      
 * This kernel modules.
 * It injects the syscall table to provide additional syscalls
 * 
 * Copyright (C) 2023 Romolo Marotta <romolo.marotta@gmail.com>
 *
 */

 

#define EXPORT_SYMTAB
#define KERNEL_MODULE

#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/stat.h>

#include <linux/version.h>
#include <linux/syscalls.h>
#include <linux/vmalloc.h>
#include <linux/proc_fs.h>
#include <asm/desc.h>



#ifndef X86_CR0_WP
#define X86_CR0_WP 0x00010000
#endif

#define NUM_VECTORS 256


#define MODNAME "idt_patcher"
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Romolo Marotta <romolo.marotta@gmail.com>");
MODULE_DESCRIPTION("Manager of IDT patching");

static inline void _write_cr0(unsigned long val) {
    unsigned long __force_order;

    /* __asm__ __volatile__( */
    asm volatile(
        "mov %0, %%cr0"
        : "+r"(val), "+m"(__force_order));
}


/* please take the two values below from the system map */
unsigned long __spurious_interrupt = 0ULL;
module_param(__spurious_interrupt, ulong, 0);


static int old_call_operand = 0x0;
static int *call_operand_address = NULL;
static int new_call_operand = 0x0;
static unsigned long next_instruction = 0x0;


#define HML_TO_ADDR(h,m,l)      ((unsigned long) (l) | ((unsigned long) (m) << 16) | ((unsigned long) (h) << 32))

static inline unsigned long get_address_entry_idt(struct desc_ptr* idt_ptr, unsigned int vector) {

    gate_desc *gate_ptr;
    gate_ptr = (gate_desc *) (idt_ptr->address + vector * sizeof(gate_desc));
    return (unsigned long) HML_TO_ADDR(gate_ptr->offset_high, gate_ptr->offset_middle, gate_ptr->offset_low);
}

static inline int valid_entry_idt(struct desc_ptr* idt_ptr, unsigned int vector) {
    gate_desc *gate_ptr;
    gate_ptr = (gate_desc *) (idt_ptr->address + vector * sizeof(gate_desc));
    return gate_ptr->bits.p;
}

void fake_isr(struct pt_regs *regs){
	
}

int install_isr(void(*new_isr)(struct pt_regs *regs)){
	unsigned long cr0;
    if(!try_module_get(THIS_MODULE)) {
      printk("%s: cannot install an isr due to concurrent module unloading\n", MODNAME);
      return -1;
    }
	if(old_call_operand == 0 || call_operand_address == NULL) return -1;

    new_call_operand = (int)(((unsigned long)new_isr) - next_instruction);
    if((unsigned long) new_isr != next_instruction+new_call_operand) printk("%s: patching seems to NOT work properly %px %lx\n", MODNAME, new_isr, next_instruction+new_call_operand);
    else printk("%s: patching seems to work properly %px %lx\n", MODNAME, new_isr, next_instruction+new_call_operand);
    cr0 = read_cr0();
    _write_cr0(cr0 & ~X86_CR0_WP);
    *call_operand_address = new_call_operand;
    _write_cr0(cr0);
    module_put(THIS_MODULE);
    
    return 0;
}

int uninstall_isr(void){
    unsigned long cr0;

    if(!try_module_get(THIS_MODULE)) {
      printk("%s: cannot uninstall an isr due to concurrent module unloading\n", MODNAME);
      return -1;
    }

    if(old_call_operand == 0 || call_operand_address == NULL) return -1;
    cr0 = read_cr0();
    _write_cr0(cr0 & ~X86_CR0_WP);
    *call_operand_address = old_call_operand;
    _write_cr0(cr0);
    module_put(THIS_MODULE);
    return 0;
}


EXPORT_SYMBOL(install_isr);
EXPORT_SYMBOL(uninstall_isr);


int parse_service_routine(unsigned char * code, unsigned char vector, unsigned char *next_isr){
    unsigned i;
    unsigned long expected_smp_spurious_address;
    long operand;
    for (i=0; i<4096; i++) {
        if(code+i>=next_isr) break;
        if (code[i] == 0xE8) {
            operand = *((int*)(code+1+i));
            next_instruction = (unsigned long)(code + i +5);
            expected_smp_spurious_address = next_instruction + operand;
            printk("%s: call/displacement found @ %px %px %lx+%lx target: %lx\n",MODNAME, code+i, (void*)expected_smp_spurious_address, next_instruction, operand, __spurious_interrupt);
            if (expected_smp_spurious_address == __spurious_interrupt ) {
                call_operand_address = (int*)(code+1+i);
                old_call_operand = *call_operand_address;
                printk("%s: match found!!!!\n",MODNAME);
                return 0;
            }
        }
    }
    return -1;
}

static inline int check_spurious_interrupt(unsigned char * code, unsigned char vector){
    return (code[0] == 0x6a && code[1] == vector && code[2] == 0xe9);
}

static unsigned long routines[NUM_VECTORS];


gate_desc old_entry;
gate_desc my_trap_desc;

int init_module(void) {
    struct desc_ptr idtr;
    unsigned int i=0, j=0;
    int ret=0;

    printk("%s: initializing\n",MODNAME);
    printk("%s: smp_spurious_interrupt %px\n",MODNAME, (void*)__spurious_interrupt);



    /* read the idtr register */
    store_idt(&idtr);

    for(;i<NUM_VECTORS;i++)
        routines[i] = get_address_entry_idt(&idtr, i);


    for(i=255;i<NUM_VECTORS;i++){
        unsigned long ptr = routines[i];
        unsigned long next_ptr = 0xffffffffffffffff;
        for(j=0;j<NUM_VECTORS;j++){
            if(routines[j] <= ptr) continue;
            if(routines[j] < next_ptr && routines[j] > ptr) next_ptr = routines[j];
        }
        if(i == 20 || i == 21 || i == 29 || i == 32 || (ptr % 16) != 0 || check_spurious_interrupt((char*)ptr,i)) continue;
        ret = parse_service_routine((char*)ptr, (unsigned char)i, (char*)next_ptr);
        
        memcpy(&old_entry, (void*)(idtr.address + i * sizeof(gate_desc)), sizeof(gate_desc));
        pack_gate(&my_trap_desc, GATE_TRAP, ptr, 0x3, 0, 0);

        if(ret==0){
            unsigned long cr0;
            cr0 = read_cr0();
            _write_cr0(cr0 & ~X86_CR0_WP);
            write_idt_entry((gate_desc*)idtr.address, i, &my_trap_desc);
            _write_cr0(cr0);
            printk("%s: Routine at vector %d:%px ENABLED:%d\n", MODNAME,i,(void*)ptr, valid_entry_idt(&idtr, i));
            break;
        }

    }
    
    printk("%s: setting up the IRQ entry\n",MODNAME);

   return ret;
}


void cleanup_module(void) {    
    struct desc_ptr idtr;
    int i;
    store_idt(&idtr);

    //uninstall_isr(); // restore original handler
    
    // restore gate to originale value
    
    for(i=255;i<NUM_VECTORS;i++){
        unsigned long cr0;
        cr0 = read_cr0();
        _write_cr0(cr0 & ~X86_CR0_WP);
        write_idt_entry((gate_desc*)idtr.address, i, &old_entry);
        _write_cr0(cr0);
    }
    printk("%s: shutting down\n",MODNAME);
}
