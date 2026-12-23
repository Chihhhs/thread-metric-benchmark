# The RTMux port, included from two sides:
#   - RTMux's tests/userland/thread-metric/Makefile, which sets TM_DIR to this
#     tree and compiles the lists below into its initramfs;
#   - the Makefile here, for check-rtmux-port, which takes RTMUX_DIR.
TM_DIR ?= .

TM_RTMUX_PORT = $(TM_DIR)/ports/rtmux/main.c $(TM_DIR)/ports/rtmux/tm_port.c \
                $(TM_DIR)/ports/rtmux/tm_irq_c906.c \
                $(TM_DIR)/ports/rtmux/tm_irq_virt.c $(TM_DIR)/src/tm_report.c
TM_RTMUX_INC  = -I$(TM_DIR)/include -I$(TM_DIR)/ports/rtmux -Dexit=tm_exit

# <program>:<source>
TM_RTMUX_TESTS = \
    tm-basic:src/basic_processing.c \
    tm-cooperative:src/cooperative_scheduling.c \
    tm-preemptive:src/preemptive_scheduling.c \
    tm-interrupt:src/interrupt_processing.c \
    tm-interrupt-preemption:src/interrupt_preemption_processing.c \
    tm-message:src/message_processing.c \
    tm-synchronization:src/synchronization_processing.c \
    tm-memory:src/memory_allocation.c \
    tm-capacity:ports/common/c906/tm-capacity.c
# Built with TM_PORT_TEST, which adds a call to the port.
TM_RTMUX_PORT_TEST = tm-port-test:ports/common/tm_port_test.c

.PHONY: check-rtmux-port
ifneq ($(RTMUX_DIR),)
check-rtmux-port:
	+$(Q)$(MAKE) -C $(RTMUX_DIR) check-thread-metric-port TM_ROOT=$(CURDIR)
else
check-rtmux-port:
	@echo "check-rtmux-port needs RTMUX_DIR=<RTMux tree>"; exit 2
endif
