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

#include <linux/kprobes.h>

int register_kprobe(struct kprobe *kp);

#define MODNAME "kallsym_lookup_name_exporter"

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Romolo Marotta <romolo.marotta@gmail.com>");
MODULE_DESCRIPTION("kallsym_lookup_name_exporter");

unsigned long (*hacked_kln)(const char *name);


EXPORT_SYMBOL(hacked_kln);

int pre_handler1 (struct kprobe *kp, struct pt_regs *regs){ hacked_kln = (void*) kp->addr;return 0;}


int init_module(void) {

struct kprobe kprobe1 = {
    .pre_handler      = pre_handler1,
    .symbol_name      = "kallsyms_lookup_name"
};

int res = register_kprobe(&kprobe1);
if(res < 0){
    printk("%s: cannot attach pre_handler1\n", MODNAME);
    return res;
}
hacked_kln = (void*) kprobe1.addr;
unregister_kprobe(&kprobe1);

return 0;
}


void cleanup_module(void) {
}
