# The tests as U-mode modules of the ThreadX Module Manager on the C906, or on
# QEMU virt with BOARD=virt. This builds the modules, tm_<test>.bin; the
# resident that loads them comes from the ThreadX tree, see its
# ports_module/risc-v64/gnu/example_build/milkv-duo256m.
#   WIRING_H, UNWIRED=1   as for CFG=TX
#   TRACE=1               the same, for a resident that is built with it, too:
#                         only that one lets a module read cycle
BOARD ?= milkv
ifneq ($(CFG),TXM)
  $(error CFG=$(CFG) is not TXM)
endif
include $(THREADX_ROOT)/ports_module/risc-v64/gnu/sources.mk

RTOS_INC   = $(TXM_INC) -I$(TXM_BOARD_DIR)
RTOS_SRCS  = $(TXM_MODULE_SRCS)
RTOS_DEPS  = $(TXM_MODULE_SRCS) $(TXM_HDRS) $(WIRING_H)
CM_SRCS   += $(TX_BOARD_DIR)/gpio.c
TM_CFLAGS += -DTXM_MODULE= -DTM_EVENT24 -DTX_TIMER_TICKS_PER_SECOND=1000
ifeq ($(BOARD),virt)
  TM_CFLAGS += -DTX_BOARD_VIRT
endif
ifeq ($(UNWIRED),1)
  TM_CFLAGS += -DTX_UNWIRED
else ifneq ($(WIRING_H),)
  RTOS_INC  += -I$(dir $(WIRING_H))
endif

ifeq ($(TRACE),1)
  # The trace adds to TX_THREAD, whose size the resident checks.
  TM_CFLAGS += -DTM_TRACE $(TX_TRACE_CFLAGS)
  RTOS_INC  += $(TM_INC) -Iports/common/c906
  RTOS_DEPS += $(TX_TRACE_HDRS) ports/common/c906/tm-operation.h
  CM_SRCS   += ports/common/c906/tm-operation.c ports/threadx/module-c906/tm-trace-request.c
endif

# All tests share window 0: the resident runs one after the other.
LDFLAGS       := $(filter-out $(TX_LDFLAGS),$(LDFLAGS)) $(TXM_MODULE_LDFLAGS) -Wl,--defsym=MODULE_SLOT=0
TM_TEST_FLAGS  = -Wl,-Map,$@.map -lgcc

TM_MODE_basic_processing                := tm-basic
TM_MODE_cooperative_scheduling          := tm-cooperative
TM_MODE_preemptive_scheduling           := tm-preemptive
TM_MODE_interrupt_processing            := tm-interrupt
TM_MODE_interrupt_preemption_processing := tm-interrupt-preemption
TM_MODE_message_processing              := tm-message
TM_MODE_synchronization_processing      := tm-synchronization
TM_MODE_memory_allocation               := tm-memory
# The two programs that compare this port with the others.
TESTS += port_test capacity
TM_SRC_port_test := ports/common/tm_port_test.c
TM_SRC_capacity  := ports/common/c906/tm-capacity.c
TM_MODE_port_test                       := tm-port-test
TM_MODE_capacity                        := tm-capacity
IMAGES = $(foreach t,$(TESTS),$(BUILD)/$(patsubst tm-%,tm_%,$(TM_MODE_$(t))).bin)
