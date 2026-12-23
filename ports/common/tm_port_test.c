/*
 * What the tests rely on in a porting layer, beyond what they check themselves.
 *
 * Each STATUS line gives a name and a value. ThreadX and RTMux must print the
 * same lines; CASE lines give the verdict on this system alone.
 */

#include "tm_api.h"

#define HANDOFFS 100000UL

enum { CONTROL, HIGH, LOW, PEER };

static int failed;
static volatile unsigned long high_runs, high_wrong, high_status, token;
static volatile unsigned long low_step, peer_runs, peer_stop;

static void status(const char *name, unsigned long value, unsigned long expected)
{
    tm_printf("STATUS\t%s\t%lu\n", name, value);
    if (value != expected) {
        failed = 1;
        tm_printf("CASE %s FAIL\n", name);
    }
}

static void high_entry(void)
{
    while (1) {
        high_runs++;
        /* The controller sets the token to the number of the run it starts. */
        if (token != high_runs)
            high_wrong++;
        high_status += (unsigned long) tm_thread_suspend(HIGH);
    }
}

static void low_entry(void)
{
    low_step = 1;
    tm_thread_suspend(LOW);
    low_step = 2;
    tm_thread_suspend(LOW);
    low_step = 3;
    tm_thread_suspend(LOW);
}

static void peer_entry(void)
{
    while (!peer_stop) {
        peer_runs++;
        tm_thread_relinquish();
    }
    tm_thread_suspend(PEER);
}

static int resume_high(void)
{
    token = high_runs + 1;
    return tm_thread_resume(HIGH);
}

#ifdef TM_PORT_TEST
/* The port calls this between its two steps into the suspended state. */
static int race;
static int race_first, race_second;

static void racer_entry(void)
{
    while (1) {
        race_first = tm_thread_resume(CONTROL);
        race_second = tm_thread_resume(CONTROL);
        tm_thread_suspend(4);
    }
}

void tm_port_suspending(int thread_id)
{
    if (thread_id != CONTROL || !race)
        return;
    if (race == 1) {
        race_first = tm_thread_resume(CONTROL);
        race_second = tm_thread_resume(CONTROL);
    } else {
        tm_thread_resume(4);
    }
}

/* A resume in that window is kept, a second one is refused, and neither leaves
 * a permit: the suspend after it waits for its own resume. */
static void races(void)
{
    int bad = 0, i;

    TM_CHECK(tm_thread_create(4, 5, racer_entry));
    for (i = 0; i < 2000; i++) {
        race = 1 + i % 2;
        race_first = race_second = -1;
        bad += tm_thread_suspend(CONTROL) != TM_SUCCESS;
        bad += race_first != TM_SUCCESS || race_second != TM_ERROR;
    }
    race = 0;
    TM_CHECK(tm_thread_resume(LOW)); /* it is in step 2 and goes to step 3 */
    TM_CHECK(tm_thread_resume(5));
    tm_thread_suspend(CONTROL);
    bad += low_step != 3;
    tm_printf("CASE resume-while-suspending %s\n", bad ? "FAIL" : "PASS");
    failed |= bad != 0;
}

/* The lowest thread: it runs once all others wait. */
static void last_entry(void)
{
    tm_thread_resume(CONTROL);
    tm_thread_suspend(5);
}
#endif

/* Printing may block the caller and let others run, so a value that a print
 * could change is read before the first one. */
static void threads(void)
{
    unsigned long i, missing = 0, extra = 0, before, resumed, runs;

    status("create-bad-id", tm_thread_create(-1, 5, high_entry), TM_ERROR);
    status("create-bad-priority", tm_thread_create(HIGH, 0, high_entry), TM_ERROR);
    status("create-high", tm_thread_create(HIGH, 5, high_entry), TM_SUCCESS);
    status("create-twice", tm_thread_create(HIGH, 5, high_entry), TM_ERROR);
    status("created-has-run", high_runs, 0);
    resumed = (unsigned long) resume_high();
    runs = high_runs;
    status("resume-created", resumed, TM_SUCCESS);
    status("preempted-by-created", runs, 1);
    resumed = (unsigned long) resume_high();
    runs = high_runs;
    status("resume-suspended", resumed, TM_SUCCESS);
    status("preempted-by-suspended", runs, 2);

    status("create-low", tm_thread_create(LOW, 20, low_entry), TM_SUCCESS);
    resumed = (unsigned long) tm_thread_resume(LOW);
    before = (unsigned long) tm_thread_resume(LOW);
    runs = low_step;
    status("resume-low", resumed, TM_SUCCESS);
    status("resume-ready", before, TM_ERROR);
    status("low-has-run", runs, 0);
    tm_thread_sleep(1);
    /* The refused resume did not carry it over its suspend. */
    status("low-suspended-itself", low_step, 1);
    status("resume-low-again", tm_thread_resume(LOW), TM_SUCCESS);
    tm_thread_sleep(1);
    status("low-suspended-again", low_step, 2);
    status("resume-self", tm_thread_resume(CONTROL), TM_ERROR);
    status("resume-bad-id", tm_thread_resume(99), TM_ERROR);

    for (i = 0; i < HANDOFFS; i++) {
        before = high_runs;
        if (resume_high() != TM_SUCCESS || high_runs == before)
            missing++;
        else if (high_runs != before + 1)
            extra++;
    }
    status("handoffs", high_runs - 2, HANDOFFS);
    status("handoffs-missing", missing, 0);
    status("handoffs-doubled", extra, 0);
    status("handoffs-early", high_wrong, 0);
    status("suspend-errors", high_status, 0);

    status("create-peer", tm_thread_create(PEER, 10, peer_entry), TM_SUCCESS);
    resumed = (unsigned long) tm_thread_resume(PEER);
    runs = peer_runs;
    missing = 0;
    for (i = 1; i <= 1000; i++) {
        tm_thread_relinquish();
        missing += peer_runs != i;
    }
    peer_stop = 1;
    tm_thread_relinquish();
    status("resume-peer", resumed, TM_SUCCESS);
    status("peer-has-run", runs, 0);
    status("relinquish-out-of-turn", missing, 0);
}

static void objects(void)
{
    unsigned long message[4] = {1, 2, 3, 4}, i;
    unsigned char *block = 0, *blocks[64];

    status("queue-create", tm_queue_create(0), TM_SUCCESS);
    status("queue-create-bad-id", tm_queue_create(9), TM_ERROR);
    status("queue-receive-empty", tm_queue_receive(0, message), TM_ERROR);
    for (i = 0; i < 64 && tm_queue_send(0, message) == TM_SUCCESS; i++)
        ;
    status("queue-messages", i, 12);
    status("queue-send-full", tm_queue_send(0, message), TM_ERROR);
    status("queue-receive", tm_queue_receive(0, message), TM_SUCCESS);
    status("queue-send-after-receive", tm_queue_send(0, message), TM_SUCCESS);
    status("queue-send-full-again", tm_queue_send(0, message), TM_ERROR);

    status("semaphore-create", tm_semaphore_create(0), TM_SUCCESS);
    status("semaphore-get", tm_semaphore_get(0), TM_SUCCESS);
    status("semaphore-get-empty", tm_semaphore_get(0), TM_ERROR);
    status("semaphore-put", tm_semaphore_put(0), TM_SUCCESS);
    status("semaphore-put-again", tm_semaphore_put(0), TM_SUCCESS);
    status("semaphore-get-1", tm_semaphore_get(0), TM_SUCCESS);
    status("semaphore-get-2", tm_semaphore_get(0), TM_SUCCESS);
    status("semaphore-get-3", tm_semaphore_get(0), TM_ERROR);

    status("pool-create", tm_memory_pool_create(0), TM_SUCCESS);
    for (i = 0; i < 64 && tm_memory_pool_allocate(0, &blocks[i]) == TM_SUCCESS;
         i++)
        ;
    status("pool-blocks", i, 15);
    status("pool-allocate-empty", tm_memory_pool_allocate(0, &block), TM_ERROR);
    status("pool-free-null", tm_memory_pool_deallocate(0, 0), TM_ERROR);
    status("pool-free", tm_memory_pool_deallocate(0, blocks[3]), TM_SUCCESS);
    status("pool-allocate-freed", tm_memory_pool_allocate(0, &block), TM_SUCCESS);
    status("pool-same-block", block == blocks[3], 1);
    status("pool-allocate-empty-again", tm_memory_pool_allocate(0, &block),
           TM_ERROR);
}

static void control_entry(void)
{
    objects();
    threads();
#ifdef TM_PORT_TEST
    races();
#endif
    if (failed)
        tm_check_fail("CASE port-test FAIL\n");
    tm_printf("CASE port-test PASS\n");
    tm_report_finish();
}

static void initialize(void)
{
#ifdef TM_PORT_TEST
    TM_CHECK(tm_thread_create(5, 31, last_entry));
#endif
    TM_CHECK(tm_thread_create(CONTROL, 10, control_entry));
    TM_CHECK(tm_thread_resume(CONTROL));
}

void tm_main(void)
{
    tm_initialize(initialize);
}
