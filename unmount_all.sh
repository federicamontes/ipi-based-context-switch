#!/bin/bash
set -e  # stop on first error

echo "[*] Unmounting modules..."


# trap-based-user-context
sudo rmmod trap-based-usercontext 2>/dev/null || true

#pte switcher
sudo rmmod the_pte_entry_switcher 2>/dev/null || true

# syscall_table_patcher
sudo rmmod syscall_table_patcher 2>/dev/null || true

# kallsyms_lookup_name_exporter
sudo rmmod kln_exporter 2>/dev/null || true

# idt_patcher
sudo rmmod idt_patcher 2>/dev/null || true

echo "[*] All modules unmounted successfully."
