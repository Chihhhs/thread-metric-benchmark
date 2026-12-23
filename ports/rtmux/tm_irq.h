#ifndef TM_IRQ_H
#define TM_IRQ_H

/* An interrupt that a store raises. open() maps the device, leaves it quiet
 * and returns its vector, or -1 after saying why not.
 */
struct tm_irq {
    int (*open)(int argc, char **argv);
    void (*fire)(void);
    void (*clear)(void);
};

extern const struct tm_irq tm_irq_c906; /* a GPIO output wired to an input */
extern const struct tm_irq tm_irq_virt; /* the RTC alarm of QEMU virt */

/* The interrupt thread, and main() while it sets up. Thread-Metric's priority 1
 * would be as high; no test uses it. A privileged process could go higher, but
 * that is where nothing of a user is meant to run.
 */
#define TM_RTMUX_HIGHEST 63

/* Take the device from the resource server and map its registers. */
volatile unsigned char *tm_irq_map(int device, unsigned long base, int *vector);

/* Start the interrupt thread; 0 if it is ready. */
int tm_irq_init(int argc, char **argv);

#endif
