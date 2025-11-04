#!/bin/bash

sudo rmmod syscall_table_patcher; sudo insmod syscall_table_patcher.ko _ni_syscall=0x$(sudo cat /proc/kallsyms | grep -w __x64_sys_ni_syscall | cut -d' ' -f1) _syscall_table=0x$(sudo cat /proc/kallsyms | grep -w sys_call_table | cut -d' ' -f1)
