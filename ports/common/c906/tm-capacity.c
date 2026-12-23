/*
 * How much the queue and the pool of a port hold. The STATUS lines must be the
 * same on ThreadX and RTMux, or the two run different message and memory tests.
 */

#include "tm_api.h"

#define MESSAGES 12
#define MOST 64

static unsigned long word(unsigned long message, unsigned long i)
{
    return (message + 1) * 0x0123456789abcdefUL + i;
}

static void fail(const char *name)
{
    tm_printf("CASE %s FAIL\n", name);
    tm_check_fail("CASE capacity FAIL\n");
}

static void queue(void)
{
    unsigned long m[4], n, i;

    TM_CHECK(tm_queue_create(0));
    for (n = 0; n < MOST; n++) {
        for (i = 0; i < 4; i++)
            m[i] = word(n, i);
        if (tm_queue_send(0, m) != TM_SUCCESS)
            break;
    }
    tm_printf("STATUS\tqueue-messages\t%lu\n", n);
    if (n != MESSAGES)
        fail("queue-messages");
    for (n = 0; n < MESSAGES; n++) {
        m[0] = m[1] = m[2] = m[3] = 0;
        if (tm_queue_receive(0, m) != TM_SUCCESS)
            fail("queue-receive");
        tm_printf("STATUS\tmessage-%lu\t%lu %lu %lu %lu\n", n, m[0], m[1], m[2],
                  m[3]);
        for (i = 0; i < 4; i++)
            if (m[i] != word(n, i))
                fail("queue-payload");
    }
    if (tm_queue_receive(0, m) == TM_SUCCESS)
        fail("queue-empty");
}

static void pool(void)
{
    static unsigned char *block[MOST];
    unsigned long round, n, i, j, first = 0;

    TM_CHECK(tm_memory_pool_create(0));
    for (round = 1; round <= 2; round++) {
        for (n = 0; n < MOST; n++) {
            if (tm_memory_pool_allocate(0, &block[n]) != TM_SUCCESS)
                break;
            for (i = 0; i < 128; i++)
                block[n][i] = (unsigned char) (n + round);
        }
        tm_printf("STATUS\tpool-blocks-%lu\t%lu\n", round, n);
        if (n == 0 || (round == 2 && n != first))
            fail("pool-refill");
        first = n;
        /* No block overlaps another. */
        for (j = 0; j < n; j++)
            for (i = 0; i < 128; i++)
                if (block[j][i] != (unsigned char) (j + round))
                    fail("pool-payload");
        for (j = 0; j < n; j++)
            if (tm_memory_pool_deallocate(0, block[j]) != TM_SUCCESS)
                fail("pool-free");
    }
}

static void entry(void)
{
    queue();
    pool();
    tm_printf("CASE capacity PASS\n");
    tm_report_finish();
}

static void initialize(void)
{
    TM_CHECK(tm_thread_create(0, 10, entry));
    TM_CHECK(tm_thread_resume(0));
}

void tm_main(void)
{
    tm_initialize(initialize);
}
