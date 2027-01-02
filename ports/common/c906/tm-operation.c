/*
 * The operations of a traced Thread-Metric test: which are sampled, how an id
 * goes from one context to the next, and the log at the end.
 *
 * An operation is one round of the test, from just before its first action to
 * the increment of the counter that ends it. Whoever hands control on leaves
 * the id in the mailbox of the receiver, next to the resume, relinquish,
 * interrupt or semaphore of the test itself, and the receiver takes it out. A
 * handoff that got lost or came twice therefore shows up as an id that is
 * missing or doubled. All contexts share one address space on every system.
 *
 * Only one operation is open at a time, and only one context runs at a time.
 * The buffer index is atomic, since a preemption may come between any two
 * instructions here.
 */

#include "tm-operation.h"
#include "tm_api.h"

/* Seven records a round in the cooperative test, 1,024 rounds by default. */
#ifndef TM_OPERATION_RECORDS
#define TM_OPERATION_RECORDS 12288
#endif
#define DEFAULT_OPERATIONS 1024
#define MOST_SAMPLE_EVERY 1024
/* Rounds that are never sampled: the first ones start the threads. */
#define WARMUP 64

#define BLOCK 4096
#define LINE 57

static struct tm_trace_record records[TM_OPERATION_RECORDS];
static unsigned long used; /* also counts the records that did not fit */

/* 1 while a sampled operation is open. The kernel's tracer reads it. */
static volatile uint32_t gate;

static enum { IDLE, SAMPLING, DONE } state;
static unsigned long sample_every, operations;
static unsigned long next_id; /* the round to sample next */
static unsigned long sampled;
static volatile unsigned long begun, ended;
static uint64_t start_cycle, start_time;

static volatile uint64_t held[TM_OPERATION_CONTEXTS];
static volatile uint64_t mail[TM_OPERATION_CONTEXTS];

static inline uint64_t rdtime(void)
{
    uint64_t t;

    __asm__ volatile("rdtime %0" : "=r"(t));
    return t;
}

#define BARRIER() __asm__ volatile("" ::: "memory")

/* The record to fill, or NULL. */
static struct tm_trace_record *reserve(void)
{
    unsigned long i = __atomic_fetch_add(&used, 1, __ATOMIC_RELAXED);

    return i < TM_OPERATION_RECORDS ? &records[i] : 0;
}

static void fill(struct tm_trace_record *r,
                 int type,
                 unsigned context,
                 uint64_t id)
{
    r->value = id;
    r->thread = 0;
    r->type = (uint8_t) type;
    r->class = 0;
    r->detail = (uint16_t) context;
}

static void start(void)
{
    sample_every = tm_trace_option("--sample-every", 1);
    operations = tm_trace_option("--trace-ops", DEFAULT_OPERATIONS);
    if (!sample_every || sample_every > MOST_SAMPLE_EVERY || !operations)
        tm_check_fail("CASE trace-arguments FAIL\n");
    next_id = (WARMUP / sample_every + 1) * sample_every;
    tm_trace_start(&gate);
    start_time = rdtime();
    start_cycle = tm_trace_clock();
    state = SAMPLING;
}

void tm_operation_begin(unsigned context)
{
    struct tm_trace_record *r;

    if (state == IDLE)
        start();
    begun++;
    if (state != SAMPLING || begun != next_id)
        return;
    next_id += sample_every;
    held[context] = begun;
    r = reserve();
    if (r)
        fill(r, TM_TRACE_BEGIN, context, begun);
    /* In this order, or a trap between the two would be in the operation but
     * not in the trace. The stamp comes last so that the operation does not pay
     * for the lines above.
     */
    gate = 1;
    BARRIER();
    if (r)
        r->stamp = tm_trace_clock();
}

void tm_operation_pass(unsigned from, unsigned to)
{
    mail[to] = held[from];
}

void tm_operation_take(unsigned context)
{
    uint64_t id = mail[context];
    struct tm_trace_record *r;

    held[context] = id;
    mail[context] = 0;
    if (!id)
        return;
    r = reserve();
    if (r) {
        r->stamp = tm_trace_clock();
        fill(r, TM_TRACE_JOIN, context, id);
    }
}

void tm_operation_end(unsigned context)
{
    uint64_t now = tm_trace_clock(), id = held[context];
    struct tm_trace_record *r;

    BARRIER();
    gate = 0;
    ended++;
    held[context] = 0;
    if (!id)
        return;
    r = reserve();
    if (r) {
        r->stamp = now;
        fill(r, TM_TRACE_END, context, id);
    }
    if (++sampled == operations)
        state = DONE;
}

/* The log. */

static uint32_t crc32(const unsigned char *p, unsigned n)
{
    uint32_t c = 0xffffffffu;
    int i;

    while (n--) {
        c ^= *p++;
        for (i = 0; i < 8; i++)
            c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1)));
    }
    return ~c;
}

static void base64_line(const unsigned char *p, unsigned n)
{
    static const char digit[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    unsigned i;

    tm_printf("R ");
    for (i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t) p[i] << 16 |
                     (i + 1 < n ? (uint32_t) p[i + 1] << 8 : 0) |
                     (i + 2 < n ? (uint32_t) p[i + 2] : 0);

        tm_putchar(digit[v >> 18]);
        tm_putchar(digit[v >> 12 & 63]);
        tm_putchar(i + 1 < n ? digit[v >> 6 & 63] : '=');
        tm_putchar(i + 2 < n ? digit[v & 63] : '=');
    }
    tm_putchar('\n');
}

static void read_operations(unsigned long first,
                            struct tm_trace_record *to,
                            unsigned n)
{
    while (n--)
        *to++ = records[first++];
}

/* 0 if nothing is missing from the stream. */
static int print_stream(const char *name,
                        const struct tm_trace_info *info,
                        void (*read)(unsigned long,
                                     struct tm_trace_record *,
                                     unsigned))
{
    /* A block is at most 4,096 bytes and holds whole records, so it is put
     * together here.
     */
    static union {
        struct tm_trace_record record[BLOCK / sizeof(struct tm_trace_record)];
        unsigned char byte[BLOCK];
    } block;
    unsigned long at = 0, blocks = 0;

    tm_printf(
        "TRACE stream name=%s hart=0 records=%lu capacity=%lu dropped=%lu "
        "unbalanced=%lu\n",
        name, info->records, info->capacity, info->dropped, info->unbalanced);
    while (at < info->records) {
        unsigned most = sizeof(block.record) / sizeof(block.record[0]);
        unsigned n =
            info->records - at < most ? (unsigned) (info->records - at) : most;
        unsigned size = n * (unsigned) sizeof(block.record[0]), i;
        uint32_t crc;
        int shift;

        read(at, block.record, n);
        for (i = 0; i < size; i += LINE)
            base64_line(block.byte + i, size - i < LINE ? size - i : LINE);
        crc = crc32(block.byte, size);
        tm_printf("C %lu ", blocks);
        for (shift = 28; shift >= 0; shift -= 4)
            tm_putchar("0123456789abcdef"[crc >> shift & 15]);
        tm_putchar('\n');
        at += n;
        blocks++;
    }
    tm_printf("TRACE stream-end name=%s blocks=%lu\n", name, blocks);
    if (info->dropped)
        tm_printf("CASE trace-dropped FAIL %s lost %lu records\n", name,
                  info->dropped);
    if (info->unbalanced)
        tm_printf("CASE trace-unbalanced FAIL %s has %lu bad frames\n", name,
                  info->unbalanced);
    return info->dropped || info->unbalanced;
}

int tm_operation_finish(void)
{
    struct tm_trace_info kernel, mine = {0, TM_OPERATION_RECORDS, 0, 0};
    uint64_t cycle, time;
    int bad;

    if (state == IDLE)
        return 0;
    gate = 0;
    state = DONE;
    time = rdtime();
    cycle = tm_trace_clock();
    tm_trace_stop(&kernel);
    mine.records = used < TM_OPERATION_RECORDS ? used : TM_OPERATION_RECORDS;
    mine.dropped = used - mine.records;

    tm_printf(
        "TRACE begin format=%d sample_every=%lu warmup=%d operations=%lu "
        "sampled=%lu rounds=%lu cycles=%lu time_ticks=%lu\n",
        TM_TRACE_FORMAT, sample_every, WARMUP, operations, sampled, ended,
        (unsigned long) (cycle - start_cycle),
        (unsigned long) (time - start_time));
    tm_trace_describe();
    bad = print_stream("operation", &mine, read_operations);
    bad |= print_stream("kernel", &kernel, tm_trace_read);
    if (sampled < operations) {
        tm_printf("CASE trace-incomplete FAIL %lu of %lu operations\n", sampled,
                  operations);
        bad = 1;
    }
    tm_printf("TRACE end\n");
    return bad;
}
