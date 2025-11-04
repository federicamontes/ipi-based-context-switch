obj-m := trap-based-usercontext.o

ABS_SYS_PATCHER := $(src)/$(SYSCALL_PATCHER)
ABS_IDT_PATCHER := $(src)/$(IDT_PATCHER)
ABS_KLN_EXPORTER:= $(src)/$(KLN_EXPORTER)
ABS_PTE_SWITCHER:= $(src)/$(PTE_SWITCHER)

ccflags-y += -I$(ABS_SYS_PATCHER)/include/ -I$(ABS_IDT_PATCHER)/include/ -I$(ABS_PTE_SWITCHER)/ -I$(src)/include -g -DDEBUG
KBUILD_EXTRA_SYMBOLS := $(ABS_SYS_PATCHER)/Module.symvers $(ABS_IDT_PATCHER)/Module.symvers $(ABS_KLN_EXPORTER)/Module.symvers $(ABS_PTE_SWITCHER)/Module.symvers

all:
	echo $(ccflags-y)
	$(MAKE) -C /lib/modules/$(shell uname -r)/build M=$(PWD) modules


clean:
	echo $(ccflags-y)
	$(MAKE) -C /lib/modules/$(shell uname -r)/build M=$(PWD) clean


