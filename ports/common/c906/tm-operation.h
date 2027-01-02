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
    /* The begin of a round that a timer starts, filed after its end. stamp:
     * cycle, value: id, thread: the time ticks from the deadline to that cycle.
     */
    TM_TRACE_RELEASE = 4,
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
    uint32_t thread; /* the running thread, 0 for none; 0 in the operation
                        stream, except for a RELEASE */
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

/* The metric fixtures of ThreadX and RTMux need more than the tests do.
 *
 * arrive: the end, in a context that the round was handed to.
 *
 * A round may also begin with an event of the hardware, where no mark can
 * stand. arm() is the begin without a record: it opens the gate for the round
 * that comes next, which context will hold. The begin of a round is filed right
 * after its end, where it costs the round nothing:
 *   began():   an interrupt, whose handler has the stamp of the trap entry.
 *   release(): a timer deadline in time ticks.
 */
void tm_operation_arrive(unsigned context);
void tm_operation_arm(unsigned context);
void tm_operation_began(unsigned context, uint64_t stamp);
void tm_operation_release(unsigned context, uint64_t deadline);

/* A context in another address space, which learns the id from the message that
 * it gets. It posts its join into a box that both can write, and whoever ended
 * the round collects it. The box has to be 0 at the start.
 */
#define TM_OPERATION_BOX 8
struct tm_operation_box {
    volatile uint64_t posted;
    volatile struct {
        uint64_t stamp, id;
    } join[TM_OPERATION_BOX];
};

static inline void tm_operation_post(struct tm_operation_box *box, uint64_t id)
{
    uint64_t now = tm_trace_clock(), i = box->posted;

    box->join[i % TM_OPERATION_BOX].stamp = now;
    box->join[i % TM_OPERATION_BOX].id = id;
    box->posted = i + 1;
}

void tm_operation_collect(const struct tm_operation_box *box, unsigned context);

/* Print the trace, once the test is over. 0 if it is whole, or the program has
 * no operations; otherwise a CASE line has said what is wrong.
 */
int tm_operation_finish(void);

#define TM_OPERATION_BEGIN(context) tm_operation_begin(context)
#define TM_OPERATION_PASS(from, to) tm_operation_pass(from, to)
#define TM_OPERATION_TAKE(context) tm_operation_take(context)
#define TM_OPERATION_END(context) tm_operation_end(context)
#define TM_OPERATION_ARRIVE(context) tm_operation_arrive(context)
#define TM_OPERATION_ARM(context) tm_operation_arm(context)
#define TM_OPERATION_BEGAN(context, stamp) tm_operation_began(context, stamp)
#define TM_OPERATION_RELEASE(context, deadline) \
    tm_operation_release(context, deadline)
#define TM_OPERATION_POST(context, box, id) tm_operation_post(box, id)
#define TM_OPERATION_COLLECT(context, box) tm_operation_collect(box, context)

#endif
