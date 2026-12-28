/*
 * The interrupt source on the Milk-V Duo 256M: a GPIO output wired to an input
 * of the same bank (Synopsys DesignWare APB GPIO, port A). The registers and
 * their order are those of gpio.c in the ThreadX example. run.sh sets the pin
 * mux in U-Boot and passes the pins of wiring.tsv.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/virtio-mmio-msg.h>

#include "tm_api.h"
#include "tm_irq.h"

#define GPIO_DR 0x00
#define GPIO_DDR 0x04
#define GPIO_INTEN 0x30
#define GPIO_INTMASK 0x34
#define GPIO_INTTYPE 0x38
#define GPIO_POLARITY 0x3c
#define GPIO_DEBOUNCE 0x48
#define GPIO_EOI 0x4c

static volatile unsigned char *dev;
static uint32_t out, in;

/* The data register with the output high, so that raising and lowering the line
 * are one store each, as in gpio.c. Nothing else may change an output of the
 * bank meanwhile.
 */
static uint32_t dr_high;

#define REG(off) (*(volatile uint32_t *) (dev + (off)))

static int gpio_open(int argc, char **argv)
{
    unsigned long base = 0;
    int in_bit = -1, out_bit = -1, irq = -1, vector, i;

    for (i = 1; i < argc; i++) {
        if (!strncmp(argv[i], "--in=", 5))
            in_bit = atoi(argv[i] + 5);
        else if (!strncmp(argv[i], "--out=", 6))
            out_bit = atoi(argv[i] + 6);
        else if (!strncmp(argv[i], "--base=", 7))
            base = strtoul(argv[i] + 7, NULL, 0);
        else if (!strncmp(argv[i], "--irq=", 6))
            irq = atoi(argv[i] + 6);
    }
    if (in_bit < 0 || in_bit > 31 || out_bit < 0 || out_bit > 31 ||
        in_bit == out_bit || irq <= 0) {
        tm_printf("tm-irq: needs --in, --out, --base and --irq\n");
        return -1;
    }
    dev = tm_irq_map(RTMUX_DEVICE_DW_GPIO, base, &vector);
    if (!dev)
        return -1;
    if (vector != irq) {
        tm_printf("tm-irq: the device has irq %d, wiring.tsv says %d\n", vector,
                  irq);
        return -1;
    }
    out = 1U << out_bit;
    in = 1U << in_bit;
    REG(GPIO_INTMASK) |= in;
    REG(GPIO_DR) &= ~out;
    REG(GPIO_DDR) = (REG(GPIO_DDR) | out) & ~in;
    REG(GPIO_DEBOUNCE) &= ~in;
    REG(GPIO_INTTYPE) |= in;  /* edge */
    REG(GPIO_POLARITY) |= in; /* rising */
    REG(GPIO_INTEN) |= in;
    REG(GPIO_EOI) = in;
    dr_high = REG(GPIO_DR) | out;
    REG(GPIO_INTMASK) &= ~in;
    __asm__ volatile("fence iorw, iorw" ::: "memory");
    return vector;
}

static void gpio_fire(void)
{
    REG(GPIO_DR) = dr_high;
    __asm__ volatile("fence iorw, iorw" ::: "memory");
}

static void gpio_clear(void)
{
    REG(GPIO_EOI) = in;
    /* The falling edge does not interrupt; it arms the next rising one. */
    REG(GPIO_DR) = dr_high & ~out;
    __asm__ volatile("fence iorw, iorw" ::: "memory");
}

const struct tm_irq tm_irq_c906 = {gpio_open, gpio_fire, gpio_clear};
