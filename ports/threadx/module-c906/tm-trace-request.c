/*
 * The system's part of a trace (tm-operation.h) in a ThreadX module: the kernel
 * stream is the resident's, so a module asks for it with requests. A trace
 * without it would be worth nothing, so a refusal ends the program.
 *
 * For the traced Thread-Metric modules and, in the ThreadX tree, those of the
 * metric fixtures.
 */

#include <stdlib.h>
#include <string.h>

#include "requests.h"
#include "tm_api.h"
#include "txm_module.h"

static void trace_request(ULONG id, ALIGN_TYPE a, ALIGN_TYPE b, ALIGN_TYPE c)
{
    UINT status = txm_module_application_request(id, a, b, c);

    if (status == TX_SUCCESS)
        return;
    tm_printf("CASE trace-request FAIL request=%lu status=%lu\n",
              (unsigned long) id, (unsigned long) status);
    exit(1);
}

void tm_trace_start(const volatile uint32_t *gate)
{
    trace_request(REQUEST_TRACE_START, (ALIGN_TYPE) gate, 0, 0);
}

void tm_trace_stop(struct tm_trace_info *info)
{
    trace_request(REQUEST_TRACE_STOP, (ALIGN_TYPE) info, 0, 0);
}

void tm_trace_read(unsigned long first, struct tm_trace_record *to, unsigned n)
{
    trace_request(REQUEST_TRACE_READ, first, (ALIGN_TYPE) to, n);
}

void tm_trace_describe(void)
{
    trace_request(REQUEST_TRACE_DESCRIBE, 0, 0, 0);
}

unsigned long tm_trace_option(const char *name, unsigned long fallback)
{
    unsigned long value = fallback;

    trace_request(REQUEST_TRACE_OPTION, (ALIGN_TYPE) name, strlen(name) + 1,
                  (ALIGN_TYPE) &value);
    return value;
}
