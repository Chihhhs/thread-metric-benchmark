/*
 * Start of a Thread-Metric test on RTMux.
 *
 *   --duration=<s> --cycles=<n>           instead of the compiled-in values
 *   --event24                             print event 0x24 per interval
 *   --outer-acq                           print kernel lock acquisitions per interval
 *   --in= --out= --base= --irq=           the GPIO loopback, from wiring.tsv
 *
 * Exit status: 0 done, 1 failed, 2 done but a test reported an error.
 */

#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "tm_api.h"
#include "tm_irq.h"

void tm_main(void);

extern int tm_event24, tm_outer_acq; /* tm_port.c */

static int errors;

/* One write per line. The tests report a bad counter in a line that starts with
 * ERROR and carry on, so the verdict has to remember it.
 */
void tm_putchar(int c)
{
    static char line[256];
    static size_t used;
    size_t done = 0;

    line[used++] = (char) c;
    if (c != '\n' && used < sizeof(line))
        return;
    if (used >= 5 && !memcmp(line, "ERROR", 5))
        errors = 1;
    while (done < used) {
        ssize_t n = write(STDOUT_FILENO, line + done, used - done);

        if (n <= 0)
            break;
        done += (size_t) n;
    }
    used = 0;
}

/* What the tests and the port call as exit(), see Makefile.inc. RTMux has no
 * atexit(), and there is no stdio buffer to flush.
 */
void tm_exit(int code)
{
    _exit(code ? 1 : errors ? 2 : 0);
}

int main(int argc, char **argv)
{
    struct sched_param param = {.sched_priority = TM_RTMUX_HIGHEST};
    int i;

    for (i = 1; i < argc; i++) {
        if (!strncmp(argv[i], "--duration=", 11))
            setenv("TM_TEST_DURATION", argv[i] + 11, 1);
        else if (!strncmp(argv[i], "--cycles=", 9))
            setenv("TM_TEST_CYCLES", argv[i] + 9, 1);
        else if (!strcmp(argv[i], "--event24"))
            tm_event24 = 1;
        else if (!strcmp(argv[i], "--outer-acq"))
            tm_outer_acq = 1;
        else if (strncmp(argv[i], "--in=", 5) && strncmp(argv[i], "--out=", 6) &&
                 strncmp(argv[i], "--base=", 7) && strncmp(argv[i], "--irq=", 6)) {
            tm_printf("%s: unknown argument %s\n", argv[0], argv[i]);
            return 1;
        }
    }
    if (sysconf(_SC_NPROCESSORS_ONLN) != 1) {
        tm_printf("%s: the tests need a machine with one processor\n", argv[0]);
        return 1;
    }
    tm_report_init();
    tm_printf("Thread-Metric: reporting interval = %d s\n", tm_test_duration);

    /* Nothing runs before the test is set up, as in tx_application_define(). */
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &param) ||
        tm_irq_init(argc, argv))
        tm_check_fail("FATAL: setup failed\n");
    tm_main();
    for (;;)
        pause();
}
