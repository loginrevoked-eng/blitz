#include "task.h"
#include <pthread.h>
#include <string.h>

typedef struct {
    pthread_t thread;
    bool spawned;
    task_runtime_t *rt;
} task_job_t;

static void *task_job_thread(void *arg) {
    task_job_t *job = (task_job_t *)arg;
    job->rt->fn((void *)&job->rt->meta);
    return NULL;
}

static bool is_task_due(const libtask_t *meta, uint64_t now_ms, uint64_t tick_interval_ms) {
    if (meta->interval == 0) {
        return meta->last_executed == 0;
    }

    uint64_t effective = (meta->interval < tick_interval_ms) ? tick_interval_ms : meta->interval;
    return (meta->last_executed == 0) || ((now_ms - meta->last_executed) >= effective);
}

size_t task_call_ready_tasks(task_executor_t *exec, uint64_t tick_interval_ms) {
    if (!exec) {
        return 0;
    }

    uint64_t now_ms = task_now_ms();
    task_job_t jobs[TASK_MAX_LIBTASKS];
    memset(jobs, 0, sizeof(jobs));
    size_t due_count = 0;

    for (size_t i = 0; i < exec->task_count; i++) {
        task_runtime_t *rt = &exec->tasks[i];
        if (!rt->loaded || !rt->fn || !is_task_due(&rt->meta, now_ms, tick_interval_ms)) {
            continue;
        }

        task_job_t *job = &jobs[due_count++];
        job->rt = rt;

        if (pthread_create(&job->thread, NULL, task_job_thread, job) == 0) {
            job->spawned = true;
        } else {
            rt->fn((void *)&rt->meta);
        }
    }

    uint64_t finished_ms = task_now_ms();
    for (size_t i = 0; i < due_count; i++) {
        if (jobs[i].spawned) {
            pthread_join(jobs[i].thread, NULL);
        }
        jobs[i].rt->meta.last_executed = finished_ms;
        task_store_upsert(&exec->db, &jobs[i].rt->meta);
    }

    return due_count;
}
