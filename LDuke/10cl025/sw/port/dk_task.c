/* dk_task.c -- LDuke: Apogee's timer task scheduler (audiolib/task_man.h) on the machine's 140 Hz tick */
/* */
/* On the PC, task_man.c reprogrammed the timer chip so that every task ran at its own rate. Here the */
/* tick interrupt calls task_tick() TICK_HZ times a second; each task collects its rate and is called once */
/* for every TICK_HZ collected (a task of 280 Hz twice a tick, one of 70 Hz every second tick). The only */
/* user is the MIDI player (audiolib/midi.c: its song's ticks per second). */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
/* the port; Apogee's scheduler interface */
#include "lduke.h"
#include "task_man.h"

/* tasks at once */
#define MAX_TASKS 4u
/* the most calls of one task in a tick (a task that cannot keep up does not stop the machine) */
#define MAX_CALLS 16u
/* yes / no */
#define YES 1
#define NO 0

/* the tasks; what each has collected */
static task g_as_tasks[MAX_TASKS];
static uint32_t g_aui32_used[MAX_TASKS];
static uint32_t g_aui32_acc[MAX_TASKS];
/* set while a task runs (task_man.h) */
volatile int TS_InInterrupt = NO;

/* a task at a rate (calls per second): its handle, or NULL when all places are taken */
task *TS_ScheduleTask(void (*pf_function)(task *), int i_rate, int i_priority, void *p_data)
{
/* local variables */
    task *ps_task;
    uint32_t ui32_index;
    uint32_t ui32_state;

/* start values */
    ps_task = NULL;
    ui32_index = 0;
    ui32_state = ints_off();
    for (ui32_index = 0; (ui32_index < MAX_TASKS) && (ps_task == NULL); ui32_index++)
    {
        if (g_aui32_used[ui32_index] == 0u)
        {
/* a free place: the task, not active until TS_Dispatch */
            ps_task = &g_as_tasks[ui32_index];
            ps_task->TaskService = pf_function;
            ps_task->data = p_data;
            ps_task->rate = i_rate;
            ps_task->count = 0;
            ps_task->priority = i_priority;
            ps_task->active = NO;
            g_aui32_acc[ui32_index] = 0;
            g_aui32_used[ui32_index] = 1u;
        }
    }
    ints_restore(ui32_state);
    return ps_task;
}

/* every scheduled task starts running */
void TS_Dispatch(void)
{
/* local variables */
    uint32_t ui32_index;

/* start values */
    ui32_index = 0;
    for (ui32_index = 0; ui32_index < MAX_TASKS; ui32_index++)
    {
        if (g_aui32_used[ui32_index] != 0u)
        {
            g_as_tasks[ui32_index].active = YES;
        }
    }
}

/* a task's new rate */
void TS_SetTaskRate(task *ps_task, int i_rate)
{
    if (ps_task != NULL)
    {
        ps_task->rate = i_rate;
    }
}

/* a task ends */
int TS_Terminate(task *ps_task)
{
/* local variables */
    uint32_t ui32_index;
    uint32_t ui32_state;
    int i_result;

/* start values */
    ui32_index = 0;
    i_result = TASK_Warning;
    ui32_state = ints_off();
    for (ui32_index = 0; ui32_index < MAX_TASKS; ui32_index++)
    {
        if ((g_aui32_used[ui32_index] != 0u) && (&g_as_tasks[ui32_index] == ps_task))
        {
            g_aui32_used[ui32_index] = 0;
            g_as_tasks[ui32_index].active = NO;
            i_result = TASK_Ok;
        }
    }
    ints_restore(ui32_state);
    return i_result;
}

/* all tasks end */
void TS_Shutdown(void)
{
/* local variables */
    uint32_t ui32_index;

/* start values */
    ui32_index = 0;
    for (ui32_index = 0; ui32_index < MAX_TASKS; ui32_index++)
    {
        g_aui32_used[ui32_index] = 0;
        g_as_tasks[ui32_index].active = NO;
    }
}

/* DOS memory locking: nothing to lock */
int TS_LockMemory(void)
{
    return TASK_Ok;
}

/* (its counterpart) */
void TS_UnlockMemory(void)
{
}

/* one tick: every active task called as often as its rate has collected */
void task_tick(void)
{
/* local variables */
    uint32_t ui32_index;
    uint32_t ui32_calls;
    task *ps_task;

/* start values */
    ui32_index = 0;
    ui32_calls = 0;
    ps_task = NULL;
    TS_InInterrupt = YES;
    for (ui32_index = 0; ui32_index < MAX_TASKS; ui32_index++)
    {
        ps_task = &g_as_tasks[ui32_index];
        if ((g_aui32_used[ui32_index] != 0u) && (ps_task->active != NO) && (ps_task->rate > 0))
        {
            g_aui32_acc[ui32_index] += (uint32_t)ps_task->rate;
            ui32_calls = 0;
/* a call for every TICK_HZ collected (a task may end itself in its call) */
            while ((g_aui32_acc[ui32_index] >= (uint32_t)TICK_HZ) && (ui32_calls < MAX_CALLS) &&
                   (g_aui32_used[ui32_index] != 0u))
            {
                g_aui32_acc[ui32_index] -= (uint32_t)TICK_HZ;
                ps_task->count++;
                ps_task->TaskService(ps_task);
                ui32_calls++;
            }
/* what could not be done in this tick is dropped */
            if (ui32_calls >= MAX_CALLS)
            {
                g_aui32_acc[ui32_index] = 0;
            }
        }
    }
    TS_InInterrupt = NO;
}
