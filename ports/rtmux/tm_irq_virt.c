/*
 * The interrupt source on QEMU virt: the goldfish RTC, whose registers and
 * interrupt number the resource server takes from hwinfo. One alarm is armed at
 * a time, and it is cleared before the next.
 */

#include <stdint.h>
#include <sys/rtmux-core.h>
#include <sys/virtio-mmio-msg.h>

#include "tm_irq.h"

#define RTC_ALARM_LOW 0x08
#define RTC_ALARM_HIGH 0x0c
#define RTC_IRQ_ENABLED 0x10
#define RTC_CLEAR_ALARM 0x14
#define RTC_CLEAR_INTERRUPT 0x1c

static volatile unsigned char *dev;

#define REG(off) (*(volatile uint32_t *) (dev + (off)))

static int rtc_open(int argc, char **argv)
{
    int vector;

    (void) argc;
    (void) argv;
    dev = tm_irq_map(RTMUX_DEVICE_GOLDFISH_RTC, RTMUX_DELEGATE_ANY_BASE, &vector);
    if (!dev)
        return -1;
    REG(RTC_CLEAR_ALARM) = 1;
    REG(RTC_CLEAR_INTERRUPT) = 1;
    REG(RTC_IRQ_ENABLED) = 1;
    return vector;
}

static void rtc_fire(void)
{
    /* An alarm in the past goes off at once. */
    REG(RTC_ALARM_HIGH) = 0;
    REG(RTC_ALARM_LOW) = 1;
}

static void rtc_clear(void)
{
    REG(RTC_CLEAR_INTERRUPT) = 1;
}

const struct tm_irq tm_irq_virt = {rtc_open, rtc_fire, rtc_clear};
