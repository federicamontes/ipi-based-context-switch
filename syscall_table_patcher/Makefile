obj-m += syscall_table_patcher.o

all: 
	make $(CARGS) KCPPFLAGS="$(FLAGS)" -C /lib/modules/$(shell uname -r)/build M=$(PWD)  modules
	
clean:
	make -C /lib/modules/$(shell uname -r)/build M=$(PWD) clean
	
