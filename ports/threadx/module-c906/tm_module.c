/*
 * Thread-Metric in one U-mode ThreadX module on the C906: start, interrupts,
 * output, verdict.
 *
 * The interrupt handler belongs to the resident. tm_cause_interrupt() raises
 * the interrupt itself, through the device page that the resident maps for
 * this module; the handler puts a semaphore, and a thread here, above all
 * others, runs tm_interrupt_preemption_handler(). The test thus pays for the
 * way into the module and back, which is what an interrupt costs there.
 *
 * tm_cause_interrupt_sync() is a plain call, as on the other C906 ports.
 */

#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "requests.h"
#include "tm_api.h"
#include "txm_module.h"

void tm_main(void);

/* Only the test that needs a handler defines it. */
__attribute__((weak)) void tm_interrupt_handler(void) {}
extern void tm_interrupt_preemption_handler(void) __attribute__((weak));
extern volatile unsigned long tm_interrupt_preemption_handler_counter
    __attribute__((weak));

static TX_SEMAPHORE *irq_semaphore;
static ULONG64 handler_stack[256];

/* gpio.c refers to it for the resident's half of the job. */
void plic_attach(unsigned irq, void (*isr)(void))
{
    (void) irq;
    (void) isr;
}

static void request(ULONG id, ALIGN_TYPE a, ALIGN_TYPE b)
{
    txm_module_application_request(id, a, b, 0);
}

void tm_cause_interrupt(void)
{
    unsigned long before = tm_interrupt_preemption_handler_counter;
    unsigned long start = rdtime();

    irq_source_fire();
    while (tm_interrupt_preemption_handler_counter == before) {
        if (rdtime() - start <= TIMEBASE_HZ / 1000)
            continue;
        /* A preemption may have used up the time: look once more. */
        if (tm_interrupt_preemption_handler_counter != before)
            break;
        tm_printf("CASE interrupt-timeout FAIL\n");
        exit(1);
    }
}

void tm_cause_interrupt_sync(void)
{
    tm_interrupt_handler();
}

static VOID handler_entry(ULONG input)
{
    (void) input;
    while (tx_semaphore_get(irq_semaphore, TX_WAIT_FOREVER) == TX_SUCCESS)
        tm_interrupt_preemption_handler();
    tm_printf("CASE irq-semaphore FAIL\n");
    exit(1);
}

static int errors;

/* One request per line. The tests report a bad counter in a line that starts
 * with ERROR and go on. */
void tm_putchar(int c)
{
    static char line[256];
    static unsigned used;

    line[used++] = (char) c;
    if (c != '\n' && used < sizeof(line))
        return;
    if (used >= 5 && !memcmp(line, "ERROR", 5))
        errors = 1;
    request(REQUEST_WRITE, (ALIGN_TYPE) line, used);
    used = 0;
}

void exit(int code)
{
#ifdef TM_TRACE
    if (!code)
        code = tm_operation_finish();
#endif
    request(REQUEST_EXIT, code ? 1 : errors ? 2 : 0, 0);
    for (;;)
        tx_thread_suspend(tx_thread_identify());
}

/* The module's start thread. Its priority is above that of every test thread,
 * so nothing runs before the test is set up, as in tx_application_define(). */
VOID txm_module_start(ULONG input)
{
    static CHAR name[] = "tm-irq";
    TX_THREAD *handler;

    (void) input;
    tm_report_init();
    tm_printf("Thread-Metric: reporting interval = %d s\n", tm_test_duration);

    if (tm_interrupt_preemption_handler &&
        (txm_module_object_pointer_get_extended(TXM_SEMAPHORE_OBJECT, name,
                                                sizeof(name) - 1,
                                                (VOID **) &irq_semaphore) ||
         txm_module_object_allocate((VOID **) &handler, sizeof(TX_THREAD)) ||
         tx_thread_create(handler, "tm-irq handler", handler_entry, 0,
                          handler_stack, sizeof(handler_stack), 0, 0,
                          TX_NO_TIME_SLICE, TX_AUTO_START)))
        tm_check_fail("FATAL: the interrupt handler thread failed\n");
    /* The resident set the pins up. Only this test has the device page. */
    if (tm_interrupt_preemption_handler)
        irq_source_prepare();
    tm_main();
}
