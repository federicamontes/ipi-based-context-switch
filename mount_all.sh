#!/bin/bash
set -e  # stop on first error

ROOT_DIR="$(pwd)"

echo "[*] Building modules..."

# idt_patcher
cd "$ROOT_DIR/idt_patcher"
make clean && make

# syscall_table_patcher
cd "$ROOT_DIR/syscall_table_patcher"
make clean && make

# kallsyms_lookup_name_exporter
cd "$ROOT_DIR/kallsyms_lookup_name_exporter"
make clean && make

# pte-switcher
cd "$ROOT_DIR/PTE-entry-switcher"
make clean
make

# trap-based-user-context
cd "$ROOT_DIR/trap-based-user-context"
make clean
./compile.sh



echo "[*] Mounting modules..."

# idt_patcher
cd "$ROOT_DIR/idt_patcher"
./mount.sh

# syscall_table_patcher
cd "$ROOT_DIR/syscall_table_patcher"
./mount.sh

# kallsyms_lookup_name_exporter
cd "$ROOT_DIR/kallsyms_lookup_name_exporter"
sudo rmmod kln_exporter 2>/dev/null || true
sudo insmod kln_exporter.ko

# pte switcher
cd "$ROOT_DIR/PTE-entry-switcher"
sudo rmmod the_pte_entry_switcher 2>/dev/null || true
sudo make mount

# trap-based-user-context
cd "$ROOT_DIR/trap-based-user-context"
sudo rmmod trap_based_usercontext 2>/dev/null || true
sudo insmod trap-based-usercontext.ko


echo "[*] All modules built and mounted successfully."
