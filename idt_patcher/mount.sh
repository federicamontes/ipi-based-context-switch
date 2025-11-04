#!/bin/bash

sudo rmmod idt_patcher; sudo insmod idt_patcher.ko __spurious_interrupt=0x$(sudo cat /proc/kallsyms | grep -w "sysvec_spurious_apic_interrupt" | head -n1 | cut -f1 -d' ')

