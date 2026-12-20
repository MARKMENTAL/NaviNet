#ifndef NAVINET_PLATFORM_STACKLESS_H
#define NAVINET_PLATFORM_STACKLESS_H

#include <poll.h>
#include <stdbool.h>
#include <stdint.h>

/*
 * Minimal stackless task/continuation support.
 *
 * A task is a normal C function with a switch-based resume point (the same
 * Duff's-device technique used by Protothreads).  Suspending returns from the
 * function, so nothing is kept on the C stack and no memory is allocated by
 * the macros.  Everything that must survive a suspension lives in the task's
 * frame structure.
 *
 * Rules for coroutine functions:
 *  - Put each SL_WAIT_FD/SL_PAUSE on its own source line.
 *  - Do not keep state in automatic variables across a wait; store it in the
 *    frame.  Locals used only within a single uninterrupted stretch are fine.
 *  - Return SL_DONE or SL_ERROR from the function; error details belong in the
 *    frame as well.
 */

enum sl_status {
    SL_ERROR = -1,
    SL_PENDING = 0,
    SL_DONE = 1
};

enum sl_wait_kind {
    SL_WAIT_RUN = 0,
    SL_WAIT_FD = 1
};

struct sl_task {
    unsigned int pc;
    enum sl_wait_kind wait_kind;
    int wait_fd;
    short wait_events;
    int64_t wait_deadline_ms;
};

static inline void sl_task_init(struct sl_task *task)
{
    if (task == NULL) {
        return;
    }
    task->pc = 0;
    task->wait_kind = SL_WAIT_RUN;
    task->wait_fd = -1;
    task->wait_events = 0;
    task->wait_deadline_ms = 0;
}

static inline void sl_task_set_run(struct sl_task *task)
{
    task->wait_kind = SL_WAIT_RUN;
    task->wait_fd = -1;
    task->wait_events = 0;
    task->wait_deadline_ms = 0;
}

static inline void sl_task_set_fd(struct sl_task *task, int fd, short events,
                                  int64_t deadline_ms)
{
    task->wait_kind = SL_WAIT_FD;
    task->wait_fd = fd;
    task->wait_events = events;
    task->wait_deadline_ms = deadline_ms;
}

static inline void sl_task_copy_wait(struct sl_task *dst, const struct sl_task *src)
{
    dst->wait_kind = src->wait_kind;
    dst->wait_fd = src->wait_fd;
    dst->wait_events = src->wait_events;
    dst->wait_deadline_ms = src->wait_deadline_ms;
}

#define SL_BEGIN(task)                                                         \
    do {                                                                       \
        (task)->wait_kind = SL_WAIT_RUN;                                       \
        switch ((task)->pc) {                                                  \
        case 0:

#define SL_END(task)                                                           \
        }                                                                      \
        (task)->pc = 0;                                                        \
        sl_task_set_run(task);                                                 \
        return SL_DONE;                                                        \
    } while (0)

/*
 * Suspend at the current source line.  The wait fields on the task object
 * must already describe what the caller should wait for.
 */
#define SL_YIELD(task)                                                         \
    do {                                                                       \
        (task)->pc = (unsigned int)__LINE__;                                   \
        return SL_PENDING;                                                     \
        case __LINE__:                                                         \
        sl_task_set_run(task);                                                 \
    } while (0)

#define SL_WAIT_FD(task, fd_, events_, deadline_)                              \
    do {                                                                       \
        sl_task_set_fd((task), (fd_), (events_), (deadline_));                 \
        (task)->pc = (unsigned int)__LINE__;                                   \
        return SL_PENDING;                                                     \
        case __LINE__:                                                         \
        sl_task_set_run(task);                                                 \
    } while (0)

/* Yield without an I/O wait; the scheduler runs the task again later. */
#define SL_PAUSE(task)                                                         \
    do {                                                                       \
        sl_task_set_run(task);                                                 \
        (task)->pc = (unsigned int)__LINE__;                                   \
        return SL_PENDING;                                                     \
        case __LINE__:                                                         \
        sl_task_set_run(task);                                                 \
    } while (0)

/*
 * Drive a child coroutine until it completes, suspending the parent whenever
 * the child is pending.  The child's wait descriptor is propagated to the
 * parent.  `result` is an lvalue that receives the child's SL_* status.
 */
#define SL_AWAIT(parent_task, child_task, call, result)                        \
    do {                                                                       \
        for (;;) {                                                             \
            (result) = (call);                                                 \
            if ((result) != SL_PENDING) {                                      \
                break;                                                         \
            }                                                                  \
            sl_task_copy_wait((parent_task), (child_task));                    \
            (parent_task)->pc = (unsigned int)__LINE__;                        \
            return SL_PENDING;                                                 \
            case __LINE__:                                                     \
            sl_task_set_run((parent_task));                                    \
        }                                                                      \
    } while (0)

#endif
