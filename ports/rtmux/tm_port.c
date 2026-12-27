/*
 * Thread-Metric on RTMux: one process, one thread per Thread-Metric thread.
 *
 * Where this differs from the ThreadX port:
 *
 *   - The interrupt handler is a thread. The kernel masks the interrupt and
 *     wakes a thread at the highest priority, which clears the device, runs
 *     tm_interrupt_preemption_handler() and unmasks.
 *   - RTMux cannot suspend the calling thread by itself, so suspend waits on a
 *     semaphore. Only the calling thread can be suspended, which is all that
 *     the tests do.
 *   - A message queue is a ring in shared memory that mq_send() and
 *     mq_receive() work on in user space, under a lock. They map the ring for
 *     each call, and that takes system calls.
 *   - The memory pool is in user space and makes no system call.
 *   - tm_cause_interrupt_sync() calls the handler in line, as on the ThreadX
 *     ports for the C906.
 *
 * The tests assume one processor.
 */

#include <errno.h>
#include <fcntl.h>
#include <mqueue.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/rtmux-core.h>
#include <sys/syspage.h>
#include <sys/virtio-mmio-msg.h>
#include <time.h>
#include <unistd.h>

#include <arch/plic-vector.h>

#include "tm_api.h"
#include "tm_irq.h"

#define TM_RTMUX_MAX_THREADS 10
#define TM_RTMUX_MAX_QUEUES 1
#define TM_RTMUX_MAX_SEMAPHORES 1
#define TM_RTMUX_MAX_MEMORY_POOLS 1

/* 400 bytes of 32-byte messages, as in the ThreadX port. */
#define TM_RTMUX_MSG_SIZE 32
#define TM_RTMUX_QUEUE_MSGS (400 / TM_RTMUX_MSG_SIZE)

/* What ThreadX fits into its 2048 bytes, each block with a pointer in front;
 * tm-capacity compares the two.
 */
#define TM_RTMUX_BLOCK_SIZE 128
#define TM_RTMUX_BLOCKS 15

/* Thread-Metric counts priorities down from 1, RTMux up to 63. */
#define TM_RTMUX_PRIORITY(p) (64 - (p))

enum { UNUSED, CREATED, RUNNING, SUSPENDING, SUSPENDED };

static struct tm_thread {
    _Atomic int state;
    sem_t wake; /* a permit exists only between a resume and its wake */
    void (*entry)(void);
    pthread_t thread;
} threads[TM_RTMUX_MAX_THREADS];

static mqd_t queues[TM_RTMUX_MAX_QUEUES];
static sem_t semaphores[TM_RTMUX_MAX_SEMAPHORES];

/* The free blocks form a list, as in ThreadX. A block is named by its number
 * plus one; the upper half of the head counts the changes, so that a preempted
 * caller notices a head that went away and came back.
 */
static struct tm_pool {
    _Atomic uint64_t head;
    _Atomic uint32_t next[TM_RTMUX_BLOCKS + 1];
    _Alignas(16) unsigned char block[TM_RTMUX_BLOCKS][TM_RTMUX_BLOCK_SIZE];
} pools[TM_RTMUX_MAX_MEMORY_POOLS];

#ifdef TM_PORT_TEST
/* tm_port_test.c acts here, where a resume races the suspend. */
void tm_port_suspending(int thread_id);
#endif

void tm_initialize(void (*test_initialization_function)(void))
{
    test_initialization_function();
}

static void wait_for(sem_t *sem)
{
    while (sem_wait(sem) == -1)
        if (errno != EINTR)
            tm_check_fail("FATAL: sem_wait failed\n");
}

static void *trampoline(void *arg)
{
    struct tm_thread *t = arg;

    wait_for(&t->wake);
    t->entry();
    return NULL;
}

/* Start a thread at an RTMux priority, whatever that of the caller. */
static int start(pthread_t *thread, int priority, void *(*fn)(void *), void *arg)
{
    struct sched_param param = {.sched_priority = priority};
    pthread_attr_t attr;
    int rc;

    if (pthread_attr_init(&attr))
        return -1;
    rc = pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED) ||
         pthread_attr_setschedpolicy(&attr, SCHED_FIFO) ||
         pthread_attr_setschedparam(&attr, &param) ||
         pthread_create(thread, &attr, fn, arg);
    pthread_attr_destroy(&attr);
    return rc ? -1 : 0;
}

int tm_thread_create(int thread_id, int priority, void (*entry_function)(void))
{
    struct tm_thread *t;

    if (thread_id < 0 || thread_id >= TM_RTMUX_MAX_THREADS || priority < 1 ||
        priority > 31 ||
        TM_RTMUX_PRIORITY(priority) > sched_get_priority_max(SCHED_FIFO))
        return TM_ERROR;
    t = &threads[thread_id];
    if (atomic_load(&t->state) != UNUSED || sem_init(&t->wake, 0, 0) == -1)
        return TM_ERROR;
    t->entry = entry_function;
    atomic_store(&t->state, CREATED);
    if (start(&t->thread, TM_RTMUX_PRIORITY(priority), trampoline, t)) {
        atomic_store(&t->state, UNUSED);
        sem_destroy(&t->wake);
        return TM_ERROR;
    }
    return TM_SUCCESS;
}

int tm_thread_resume(int thread_id)
{
    struct tm_thread *t;
    int state;

    if (thread_id < 0 || thread_id >= TM_RTMUX_MAX_THREADS)
        return TM_ERROR;
    t = &threads[thread_id];
    state = atomic_load(&t->state);
    do {
        /* As tx_thread_resume(), and no permit is left behind. */
        if (state == UNUSED || state == RUNNING)
            return TM_ERROR;
    } while (!atomic_compare_exchange_weak(&t->state, &state, RUNNING));

    /* A thread caught on its way into the wait sees the state instead. */
    if (state != SUSPENDING && sem_post(&t->wake) == -1)
        return TM_ERROR;
    return TM_SUCCESS;
}

int tm_thread_suspend(int thread_id)
{
    struct tm_thread *t;
    int state = SUSPENDING;

    if (thread_id < 0 || thread_id >= TM_RTMUX_MAX_THREADS)
        return TM_ERROR;
    t = &threads[thread_id];
    if (atomic_load(&t->state) != RUNNING ||
        !pthread_equal(t->thread, pthread_self()))
        return TM_ERROR;
    atomic_store(&t->state, SUSPENDING);
#ifdef TM_PORT_TEST
    tm_port_suspending(thread_id);
#endif
    if (atomic_compare_exchange_strong(&t->state, &state, SUSPENDED))
        wait_for(&t->wake);
    return TM_SUCCESS;
}

void tm_thread_relinquish(void)
{
    sched_yield();
}

/* --event24: report event 0x24 of the C906, the cycles in which an interrupt
 * was pending and masked. Needs rtmux.hpm=1, or reading the counter traps.
 */
int tm_event24;

static unsigned long masked_cycles(void)
{
    unsigned long v = 0;

    if (tm_event24)
        __asm__ volatile("csrr %0, hpmcounter5" : "=r"(v));
    return v;
}

/* --outer-acq: report how often an interval took a kernel lock with none held.
 * Needs RTMux built with CONFIG_INSTRUMENTATION. The count includes the reads
 * themselves, which do not grow with the interval.
 */
int tm_outer_acq;

static unsigned long outer_acquisitions(void)
{
    static char buf[32768];
    size_t used = 0;
    ssize_t n;
    char *p;
    int fd;

    if (!tm_outer_acq)
        return 0;
    fd = open("/sys/kstats", O_RDONLY);
    while (fd != -1 && used < sizeof(buf) - 1 &&
           (n = read(fd, buf + used, sizeof(buf) - 1 - used)) > 0)
        used += (size_t) n;
    if (fd != -1)
        close(fd);
    buf[used] = 0;
    p = strstr(buf, "lock.outer_acq=");
    if (!p) {
        tm_printf("ERROR: no lock.outer_acq in /sys/kstats\n");
        exit(1);
    }
    return strtoul(p + 15, NULL, 10);
}

static unsigned long rdtime(void)
{
    unsigned long t;

    __asm__ volatile("rdtime %0" : "=r"(t));
    return t;
}

void tm_thread_sleep(int seconds)
{
    struct timespec left = {.tv_sec = seconds};
    unsigned long acquired = outer_acquisitions();
    unsigned long masked = masked_cycles(), start = rdtime(), end;

    while (nanosleep(&left, &left) == -1 && errno == EINTR)
        ;
    end = rdtime();
    masked = masked_cycles() - masked;
    if (tm_outer_acq)
        tm_printf("OUTERACQ total=%lu\n", outer_acquisitions() - acquired);
    if (tm_event24)
        tm_printf("EVENT24 metric=M1 total=%lu\n", masked);
    /* Record the length of each interval in `time` ticks. */
    tm_printf("interval: time_ticks=%lu\n", end - start);
}

int tm_queue_create(int queue_id)
{
    struct mq_attr attr = {.mq_maxmsg = TM_RTMUX_QUEUE_MSGS,
                           .mq_msgsize = TM_RTMUX_MSG_SIZE};
    char name[32];

    if (queue_id < 0 || queue_id >= TM_RTMUX_MAX_QUEUES)
        return TM_ERROR;
    snprintf(name, sizeof(name), "/tm-%d-%d", (int) getpid(), queue_id);
    queues[queue_id] =
        mq_open(name, O_RDWR | O_CREAT | O_EXCL | O_NONBLOCK, 0600, &attr);
    if (queues[queue_id] == (mqd_t) -1)
        return TM_ERROR;
    mq_unlink(name);
    return TM_SUCCESS;
}

int tm_queue_send(int queue_id, unsigned long *message_ptr)
{
    if (queue_id < 0 || queue_id >= TM_RTMUX_MAX_QUEUES)
        return TM_ERROR;
    return mq_send(queues[queue_id], (const char *) message_ptr,
                   TM_RTMUX_MSG_SIZE, 0) == 0
               ? TM_SUCCESS
               : TM_ERROR;
}

int tm_queue_receive(int queue_id, unsigned long *message_ptr)
{
    if (queue_id < 0 || queue_id >= TM_RTMUX_MAX_QUEUES)
        return TM_ERROR;
    return mq_receive(queues[queue_id], (char *) message_ptr, TM_RTMUX_MSG_SIZE,
                      NULL) == TM_RTMUX_MSG_SIZE
               ? TM_SUCCESS
               : TM_ERROR;
}

int tm_semaphore_create(int semaphore_id)
{
    if (semaphore_id < 0 || semaphore_id >= TM_RTMUX_MAX_SEMAPHORES)
        return TM_ERROR;
    return sem_init(&semaphores[semaphore_id], 0, 1) == 0 ? TM_SUCCESS
                                                          : TM_ERROR;
}

int tm_semaphore_get(int semaphore_id)
{
    if (semaphore_id < 0 || semaphore_id >= TM_RTMUX_MAX_SEMAPHORES)
        return TM_ERROR;
    return sem_trywait(&semaphores[semaphore_id]) == 0 ? TM_SUCCESS : TM_ERROR;
}

int tm_semaphore_put(int semaphore_id)
{
    if (semaphore_id < 0 || semaphore_id >= TM_RTMUX_MAX_SEMAPHORES)
        return TM_ERROR;
    return sem_post(&semaphores[semaphore_id]) == 0 ? TM_SUCCESS : TM_ERROR;
}

#define HEAD(old, block) ((((old) >> 32) + 1) << 32 | (block))

int tm_memory_pool_create(int pool_id)
{
    struct tm_pool *p;
    uint32_t i;

    if (pool_id < 0 || pool_id >= TM_RTMUX_MAX_MEMORY_POOLS)
        return TM_ERROR;
    p = &pools[pool_id];
    for (i = 1; i <= TM_RTMUX_BLOCKS; i++)
        atomic_store(&p->next[i], i < TM_RTMUX_BLOCKS ? i + 1 : 0);
    atomic_store(&p->head, 1);
    return TM_SUCCESS;
}

int tm_memory_pool_allocate(int pool_id, unsigned char **memory_ptr)
{
    struct tm_pool *p;
    uint64_t head;
    uint32_t block;

    if (pool_id < 0 || pool_id >= TM_RTMUX_MAX_MEMORY_POOLS)
        return TM_ERROR;
    p = &pools[pool_id];
    head = atomic_load_explicit(&p->head, memory_order_acquire);
    do {
        block = (uint32_t) head;
        if (!block)
            return TM_ERROR;
    } while (!atomic_compare_exchange_weak_explicit(
        &p->head, &head,
        HEAD(head, atomic_load_explicit(&p->next[block], memory_order_relaxed)),
        memory_order_acquire, memory_order_acquire));
    *memory_ptr = p->block[block - 1];
    return TM_SUCCESS;
}

int tm_memory_pool_deallocate(int pool_id, unsigned char *memory_ptr)
{
    struct tm_pool *p;
    uintptr_t offset;
    uint64_t head;
    uint32_t block;

    if (pool_id < 0 || pool_id >= TM_RTMUX_MAX_MEMORY_POOLS)
        return TM_ERROR;
    p = &pools[pool_id];
    offset = (uintptr_t) memory_ptr - (uintptr_t) p->block;
    if (offset >= sizeof(p->block) || offset % TM_RTMUX_BLOCK_SIZE)
        return TM_ERROR;
    block = (uint32_t) (offset / TM_RTMUX_BLOCK_SIZE) + 1;
    head = atomic_load_explicit(&p->head, memory_order_relaxed);
    do {
        atomic_store_explicit(&p->next[block], (uint32_t) head,
                              memory_order_relaxed);
    } while (!atomic_compare_exchange_weak_explicit(
        &p->head, &head, HEAD(head, block), memory_order_release,
        memory_order_relaxed));
    return TM_SUCCESS;
}

/* Interrupts. Only the test that needs a handler defines it. */

__attribute__((weak)) void tm_interrupt_handler(void) {}
extern void tm_interrupt_preemption_handler(void) __attribute__((weak));
extern volatile unsigned long tm_interrupt_preemption_handler_counter
    __attribute__((weak));

static const struct tm_irq *irq;
static int irq_vector;
static sem_t irq_ready;
static int irq_error = -1;

volatile unsigned char *tm_irq_map(int device, unsigned long base, int *vector)
{
    struct rtmux_resource_handle h;
    void *p;
    int rc = rtmux_delegate_device(device, 0x1000, base, &h);

    if (rc != EOK) {
        tm_printf("tm-irq: cannot take the device: %s\n", strerror(rc));
        return NULL;
    }
    p = mmap(0, 0x1000, PROT_READ | PROT_WRITE | PROT_NOCACHE,
             MAP_PHYS | MAP_SHARED, NOFD, (off_t) h.base);
    if (p == MAP_FAILED) {
        tm_printf("tm-irq: cannot map the device: %s\n", strerror(errno));
        return NULL;
    }
    *vector = h.irq_vector;
    return p;
}

static void *interrupt_thread(void *arg)
{
    int id;

    (void) arg;
    id = interrupt_attach_thread(PLIC_VECTOR_BASE + irq_vector, 0);
    irq_error = id == -1 ? errno : 0;
    sem_post(&irq_ready);
    if (id == -1)
        return NULL;
    for (;;) {
        if (interrupt_wait(0, NULL) == -1)
            tm_check_fail("CASE interrupt-wait FAIL\n");
        irq->clear();
        tm_interrupt_preemption_handler();
        if (__interrupt_unmask(PLIC_VECTOR_BASE + irq_vector, id) == -1)
            tm_check_fail("CASE interrupt-unmask FAIL\n");
    }
}

int tm_irq_init(int argc, char **argv)
{
    pthread_t thread;
    int i;

    if (!tm_interrupt_preemption_handler)
        return 0;
    irq = &tm_irq_virt;
    for (i = 1; i < argc; i++)
        if (!strncmp(argv[i], "--base=", 7))
            irq = &tm_irq_c906;
    irq_vector = irq->open(argc, argv);
    if (irq_vector < 0)
        return -1;
    /* Attaching a thread needs the I/O privilege. */
    if (thread_ctl(RTMUX_TCTL_IO, 0) == -1 || sem_init(&irq_ready, 0, 0) == -1 ||
        start(&thread, TM_RTMUX_HIGHEST, interrupt_thread, NULL)) {
        tm_printf("tm-irq: no interrupt thread: %s\n", strerror(errno));
        return -1;
    }
    wait_for(&irq_ready);
    if (irq_error)
        tm_printf("tm-irq: cannot attach vector %d: %s\n", irq_vector,
                  strerror(irq_error));
    return irq_error ? -1 : 0;
}

void tm_cause_interrupt(void)
{
    unsigned long before = tm_interrupt_preemption_handler_counter;
    unsigned long start = rdtime();
    static unsigned long limit;

    if (!limit)
        limit = SYSPAGE_ENTRY(qtime)->cycles_per_sec / 1000;
    irq->fire();
    while (tm_interrupt_preemption_handler_counter == before) {
        if (rdtime() - start <= limit)
            continue;
        /* A preemption may have used up the time: look once more. */
        if (tm_interrupt_preemption_handler_counter != before)
            break;
        tm_check_fail("CASE interrupt-timeout FAIL\n");
    }
}

void tm_cause_interrupt_sync(void)
{
    tm_interrupt_handler();
}
