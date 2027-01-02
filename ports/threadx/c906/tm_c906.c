/*
 * Thread-Metric on ThreadX in S-mode on the C906: interrupts, output, verdict.
 *
 * tm_cause_interrupt() raises a real external interrupt through the PLIC, so
 * the test pays for trap entry, claim, completion and the preemption.
 *
 * tm_cause_interrupt_sync() deviates from the Cortex-M port, which masks
 * interrupts and fakes an ISR context around the handler. Here, as on the
 * ThreadX module and RTMux ports, it is a plain call, so the in-line body is
 * the same on all three systems. The services that the handler uses are safe
 * in thread context.
 */

#include <stdlib.h>
#include "board.h"
#include "tm_api.h"

/* Only the test that needs a handler defines it. */
__attribute__((weak)) void tm_interrupt_handler(void) {}
__attribute__((weak)) void tm_interrupt_preemption_handler(void) {}
extern volatile unsigned long tm_interrupt_preemption_handler_counter
    __attribute__((weak));

void tm_cause_interrupt(void)
{
    static int ready;
    unsigned long before = tm_interrupt_preemption_handler_counter;
    unsigned long start;

    if (!ready) {
        irq_source_init(tm_interrupt_preemption_handler);
        ready = 1;
    }

    start = rdtime();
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

static int errors;

/* The console sends whole lines. The tests report a bad counter in a line that
 * starts with ERROR and carry on, so the verdict has to remember it.
 */
void tm_putchar(int c)
{
    static const char word[] = "ERROR";
    static unsigned matched;

    if (c == '\n')
        matched = 0;
    else if (matched < sizeof(word) - 1) {
        matched = c == word[matched] ? matched + 1 : sizeof(word);
        if (matched == sizeof(word) - 1)
            errors = 1;
    }
    console_putc(c);
}

void exit(int code)
{
#ifdef TM_TRACE
    if (!code)
        code = tm_operation_finish();
#endif
    board_finish(code ? 1 : errors ? 2 : 0);
}
