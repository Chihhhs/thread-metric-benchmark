# ThreadX on the C906, or on QEMU virt with BOARD=virt.
#   CFG=TX      1,000 ticks per second, error checking on
#   CFG=TX100   TX at ThreadX's default of 100 ticks per second
#   CFG=TXnc    TX without error checking
#   WIRING_H    the pins of the GPIO loopback, from the example's build.sh
#   TRACE=1     with the trace points of the decomposition, TX only, in a build
#               directory of its own; such an image is not a measurement of M1
#   UNWIRED=1   compile and link only; tm_cause_interrupt() then always fails
BOARD ?= milkv
ifeq ($(filter $(CFG),TX TX100 TXnc),)
  $(error CFG=$(CFG) is not TX, TX100 or TXnc)
endif

RTOS_INC   = $(TX_INC)
RTOS_SRCS  = $(TX_SRCS) $(TX_BOARD_SRCS)
RTOS_DEPS  = $(TX_SRCS) $(TX_BOARD_SRCS) $(TX_HDRS) $(WIRING_H)
CM_SRCS   += ports/threadx/c906/tm_c906.c

TX_BUILD_ID ?= $(shell git -C $(THREADX_ROOT) describe --always --dirty \
    --abbrev=12 --exclude='*')-$(shell git describe --always --dirty \
    --abbrev=12 --exclude='*')
TM_CFLAGS += -DTM_EVENT24 -DTX_TIMER_TICKS_PER_SECOND=$(if $(filter TX100,$(CFG)),100,1000) \
             -DTX_CONFIG_NAME=\"$(CFG)$(if $(filter 1,$(TRACE)),+t)\" -DTX_BUILD_ID=\"$(TX_BUILD_ID)\"
ifeq ($(BOARD),virt)
  TM_CFLAGS += -DTX_BOARD_VIRT
endif
ifeq ($(UNWIRED),1)
  TM_CFLAGS += -DTX_UNWIRED
else ifneq ($(WIRING_H),)
  RTOS_INC  += -I$(dir $(WIRING_H))
endif

# The verdict names the mode, so board.c is built once per test: the copy in
# the library is not pulled in.
TM_MODE_basic_processing                := tm-basic
TM_MODE_cooperative_scheduling          := tm-cooperative
TM_MODE_preemptive_scheduling           := tm-preemptive
TM_MODE_interrupt_processing            := tm-interrupt
TM_MODE_interrupt_preemption_processing := tm-interrupt-preemption
TM_MODE_message_processing              := tm-message
TM_MODE_synchronization_processing      := tm-synchronization
TM_MODE_memory_allocation               := tm-memory
# The two programs that compare this port with the RTMux one.
TESTS += port_test capacity
TM_SRC_port_test := ports/common/tm_port_test.c
TM_SRC_capacity  := ports/common/c906/tm-capacity.c
TM_MODE_port_test                       := tm-port-test
TM_MODE_capacity                        := tm-capacity
RTOS_SRCS     := $(filter-out %/board.c %/entry.S,$(RTOS_SRCS))
CM_SRCS       += $(TX_BOARD_DIR)/board.c $(TX_BOARD_DIR)/entry.S
TM_TEST_FLAGS  = -DTX_MODE=\"$(TM_MODE_$*)\" -Wl,-Map,$@.map -lgcc

ifeq ($(TRACE),1)
  ifneq ($(CFG),TX)
    $(error TRACE=1 needs CFG=TX, not $(CFG))
  endif
  TM_CFLAGS     += -DTM_TRACE $(TX_TRACE_CFLAGS)
  RTOS_INC      += $(TM_INC) -Iports/common/c906
  RTOS_SRCS     += $(TX_TRACE_SRCS)
  RTOS_DEPS     += $(TX_TRACE_SRCS) $(TX_TRACE_HDRS) ports/common/c906/tm-operation.h
  CM_SRCS       += ports/common/c906/tm-operation.c
  TM_TEST_FLAGS += $(TX_TRACE_LDFLAGS)
endif

# Raw images under the names that run.sh loads.
IMAGES = $(foreach t,$(TESTS),$(BUILD)/$(patsubst tm-%,tm_%,$(TM_MODE_$(t))).bin)
