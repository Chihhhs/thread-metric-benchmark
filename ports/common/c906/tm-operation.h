/*
 * Operation ids and trace records of the traced Thread-Metric builds
 * (TM_TRACE).
 *
 * The format and its rules are in RTMux's docs/wcet/trace-format.md. ThreadX,
 * its modules and RTMux all write these records; a system that cannot include
 * this file has to keep the same layout and numbers.
 */

#ifndef TM_OPERATION_H
#define TM_OPERATION_H

#include <stdint.h>

#define TM_TRACE_FORMAT 1

enum tm_trace_type {
    /* The operation stream, written by tm-operation.c. */
    TM_TRACE_BEGIN = 1, /* value: id, detail: context */
    TM_TRACE_JOIN = 2,
    TM_TRACE_END = 3,
    /* The kernel stream. value: the open frames before the event, except that
     * SWITCH_IN has those of the incoming thread.
     */
    TM_TRACE_ENTER = 16,
    TM_TRACE_EXIT = 17,
    TM_TRACE_SWITCH_OUT = 18,
    TM_TRACE_SWITCH_IN = 19
};

/* What a frame is. The open frames of a context are packed into 64 bits, one
 * class per byte and the innermost in the lowest, so at most eight nest.
 */
enum tm_trace_class {
    TM_TRACE_TRAP = 1,    /* detail: TM_TRACE_CAUSE(scause) */
    TM_TRACE_SERVICE = 2, /* detail: a number that a name line explains */
    TM_TRACE_SBI = 3,     /* the same */
    TM_TRACE_LOCK = 4,    /* an outermost kernel lock; the same */
    TM_TRACE_CHECK = 5    /* argument checks of the module manager; the same */
};

#define TM_TRACE_CAUSE(scause) \
    ((uint16_t) (((scause) >> 63) << 15 | ((scause) & 0x7fff)))

struct tm_trace_record {
    uint64_t stamp; /* cycle */
    uint64_t value;
    uint32_t
        thread; /* the running thread, 0 for none; 0 in the operation stream */
    uint8_t type;
    uint8_t class;
    uint16_t detail;
};

_Static_assert(sizeof(struct tm_trace_record) == 24,
               "the format fixes 24 bytes");

struct tm_trace_info {
    unsigned long records, capacity;
    unsigned long dropped; /* events that found the buffer full */
    unsigned long
        unbalanced; /* exits that did not match, and frames too deep */
};

/* U-mode needs scounteren.CY for this. */
static inline uint64_t tm_trace_clock(void)
{
    uint64_t t;

    __asm__ volatile("rdcycle %0" : "=r"(t));
    return t;
}

/* What the system provides, all called in thread context.
 *
 * start: clear the kernel stream and record an event whenever *gate is not 0.
 * stop:  record no more, and say what there is.
 * read:  copy records first to first + n - 1, all of which exist.
 * describe: print the TRACE run, name and thread lines with tm_printf().
 * option: the number of an argument such as --sample-every=4, or fallback.
 */
void tm_trace_start(const volatile uint32_t *gate);
void tm_trace_stop(struct tm_trace_info *info);
void tm_trace_read(unsigned long first, struct tm_trace_record *to, unsigned n);
void tm_trace_describe(void);
unsigned long tm_trace_option(const char *name, unsigned long fallback);

/* The contexts of a test: its threads by Thread-Metric id, and its handler. */
#define TM_OPERATION_HANDLER 8
#define TM_OPERATION_CONTEXTS 9

void tm_operation_begin(unsigned context);
void tm_operation_pass(unsigned from, unsigned to);
void tm_operation_take(unsigned context);
void tm_operation_end(unsigned context);

/* Print the trace, once the test is over. 0 if it is whole, or the program has
 * no operations; otherwise a CASE line has said what is wrong.
 */
int tm_operation_finish(void);

#define TM_OPERATION_BEGIN(context) tm_operation_begin(context)
#define TM_OPERATION_PASS(from, to) tm_operation_pass(from, to)
#define TM_OPERATION_TAKE(context) tm_operation_take(context)
#define TM_OPERATION_END(context) tm_operation_end(context)

#endif
