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
#include <asm/current.h>
#include <linux/sched.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>


#include <linux/kprobes.h>


#include "include/syscall_table_patcher.h"


#ifndef X86_CR0_WP
#define X86_CR0_WP 0x00010000
#endif

#define MAX_SYSCALL_NAME_LEN 64

#define MODNAME "systable_patcher"
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Romolo Marotta <romolo.marotta@gmail.com>");
MODULE_DESCRIPTION("Manager of syscall table patching");

static inline void _write_cr0(unsigned long val) {
    unsigned long __force_order;

    asm volatile(
        "mov %0, %%cr0"
        : "+r"(val), "+m"(__force_order));
}


const char *subdirs[NUM_SYSCALLS];
struct proc_dir_entry *parent;

spinlock_t descriptors_lock;

int  num_free_entries = 0;
int  num_used_entries = 0;
int  *entries;
int  *used;
char *sys_names;

#define get_sysname(x) (sys_names+(x)*MAX_SYSCALL_NAME_LEN)

/* please take the two values below from the system map */
unsigned long _syscall_table = 0x0;
module_param(_syscall_table, ulong, 0660);
EXPORT_SYMBOL(_syscall_table); // make it visible to other modules

unsigned long _ni_syscall = 0ULL; 
module_param(_ni_syscall, ulong, 0);

char parent_directory_str[]     = "syscall_table_patcher";

static ssize_t read_proc(struct file *filp,char *buf,size_t count,loff_t *offp ) {
    int len=0;
    int i = 0;
    int res = -1;
    char pbuf[16];

    for(i=0; i<num_free_entries;i++) {
        if(!strcmp(filp->f_path.dentry->d_iname, get_sysname(i)))
            res = i;
    }

    if(res == -1)
        return -EFAULT;
    
    for(i=0;i<16;i++)pbuf[i]='\0';
    len = sprintf(pbuf,"%d\n", used[res]);
    if(*offp != 0)
      return 0;
    if(copy_to_user(buf,pbuf,len+1))
      return -EFAULT;
    *offp = len;
    return len;
}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5,6,0)
struct proc_ops  proc_fops = {
proc_read:
#else
struct file_operations proc_fops ={
read:
#endif
    read_proc,
};

#if LINUX_VERSION_CODE >= KERNEL_VERSION(4,17,0)
__SYSCALL_DEFINEx(2, _trial, unsigned long, A, unsigned long, B){
#else
asmlinkage long sys_trial(unsigned long A, unsigned long B){
#endif

        printk("%s: thread %d requests a trial sys_call with %lu and %lu as parameters\n",MODNAME,current->pid,A,B);

        return 0;

}




#if LINUX_VERSION_CODE >= KERNEL_VERSION(4,17,0)
static unsigned long sys_trial = (unsigned long) __x64_sys_trial;   
#endif

int install_syscall(char* syscall_name, void* funcp){ 
    unsigned long cr0;
    unsigned long * p = (unsigned long *) _syscall_table;
	int res = -1;
	int i = 0;
    if(!try_module_get(THIS_MODULE)) {
      printk("%s: cannot install a syscall due to concurrent module unloading\n", MODNAME);
      return res;
    }
	spin_lock(&descriptors_lock);
	
	  if(!funcp) goto out;
	  if(num_used_entries == num_free_entries) goto out;
	  if(strlen(syscall_name) > MAX_SYSCALL_NAME_LEN-1) goto out;
	
      for(i=0;i<num_free_entries;i++) if(!strcmp(syscall_name,get_sysname(i))) break;
      if(i != num_free_entries) goto out;

	  for(i=0;i<num_free_entries;i++) if(!used[i]) break;

      cr0 = read_cr0();
      _write_cr0(cr0 & ~X86_CR0_WP);
      p[entries[i]] = (unsigned long) funcp;
      _write_cr0(cr0);

      used[i] = entries[i];
      strcpy(get_sysname(i), syscall_name);
      proc_create(syscall_name,     0444, parent, &proc_fops);
      num_used_entries++;
      res = i;   
      //try_module_get(THIS_MODULE);

out:
	spin_unlock(&descriptors_lock);
    module_put(THIS_MODULE);
    if(res != -1) printk("%s: installed %s - %px=%px into %d free entry with number %d\n", MODNAME, syscall_name, funcp,  (unsigned long*) p[used[res]], res, used[res]);
    return res; 
}

int uninstall_syscall(char* syscall_name){
    unsigned long cr0;
    unsigned long * p = (unsigned long *) _syscall_table;
	int res = -1;
    int i;
    if(!try_module_get(THIS_MODULE)) {
      printk("%s: cannot install a syscall due to concurrent module unloading\n", MODNAME);
      return res;
    }
	spin_lock(&descriptors_lock);
    for(i=0; i<num_free_entries;i++) {
        if(!strcmp(syscall_name, get_sysname(i)))
            res = i;
    }

    if(res == -1) goto out;
    cr0 = read_cr0();
    _write_cr0(cr0 & ~X86_CR0_WP);
    p[used[res]] = (unsigned long) _ni_syscall;
    _write_cr0(cr0);

    num_used_entries--;
    get_sysname(res)[0] = '\0';
    used[res]=0;
    remove_proc_entry(syscall_name, parent);
    //module_put(THIS_MODULE);
out:
	spin_unlock(&descriptors_lock);    
    if(res != -1){
        module_put(THIS_MODULE);
        printk("%s: %s uninstalled\n", MODNAME, syscall_name);
    }
    return res; 	
}

EXPORT_SYMBOL(install_syscall);
EXPORT_SYMBOL(uninstall_syscall);




int init_module(void) {
    unsigned long * p = (unsigned long *) _syscall_table;
    int i,j;
    int ret = 0;
    unsigned long data_size = 0;
    
    printk("%s: initializing\n",MODNAME);
    printk("%s: SYS_TABLE %px\n",MODNAME, (void*)_syscall_table);
    printk("%s: NI_SYSCALL %px\n",MODNAME, (void*)_ni_syscall);


   

    parent = proc_mkdir(parent_directory_str, NULL);

    for (i=0; i<NUM_SYSCALLS; i++){
        if (p[i] == _ni_syscall){
            num_free_entries++;
        }
    }
	
	data_size += sizeof(int)*num_free_entries; // for storing indexes of the syscall table
	data_size += sizeof(int)*num_free_entries; // for storing the status of a given free entry (USED >0, UNUSED 0)
	data_size += MAX_SYSCALL_NAME_LEN*num_free_entries; // for storing the name of a new syscall
    
    entries = vmalloc(data_size);

    j = -1;
    for (i=0; i<NUM_SYSCALLS; i++){
        if (p[i] == _ni_syscall){
            printk("%s: table entry %d keeps address %px\n",MODNAME,i,(void*)p[i]);
            j++;
            entries[j] = i;
        }
    }

   used = entries + num_free_entries;
   sys_names= (char*)(used + num_free_entries);
   
   install_syscall("sys_trial", (void*)sys_trial);
   uninstall_syscall("sys_trial");
   printk("%s: found %d free entires\n", MODNAME, num_free_entries);

   return ret;
}


void cleanup_module(void) {
    printk("%s: shutting down\n",MODNAME);



 
    remove_proc_entry(parent_directory_str, NULL);
    vfree(entries);

    printk("%s: sys-call table restored to its original content\n",MODNAME);
}
