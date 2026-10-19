/*
 * job_tool.c - command bodies for the job queue tool.  Queueing
 * records metadata only (no mount, no image write); `job push` runs
 * the validate-then-execute pipeline in vm/src/job.c.
 */

#include "job_cli.h"
#include "job.h"

#include <stdio.h>
#include <string.h>

int
job_cmd_queue(int force, const char *src, const char *part,
              const char *dst)
{
    JOB_STORE store;
    char err[512] = "";
    unsigned long id = 0;
    unsigned long dedup = 0;

    if (job_store_open(&store, job_queue_dir_default(),
                       err, sizeof(err)) != 0)
    {
        fprintf(stderr, "error: %s\n", err);
        return 1;
    }
    if (job_queue_add(&store, src, part, dst, force,
                      &id, &dedup, err, sizeof(err)) != 0)
    {
        fprintf(stderr, "error: %s\n", err);
        return 1;
    }
    if (dedup != 0)
    {
        printf("deduplicated: identical payload for %s:%s is already "
               "queued as job %lu\n", part, dst, dedup);
        return 0;
    }
    printf("queued job %lu: %s -> %s:%s%s\n",
           id, src, part, dst, force ? "  [--force]" : "");
    printf("(staged only; run 'job push' to execute)\n");
    return 0;
}

int
job_cmd_push(void)
{
    JOB_STORE store;
    char err[512] = "";

    if (job_store_open(&store, job_queue_dir_default(),
                       err, sizeof(err)) != 0)
    {
        fprintf(stderr, "error: %s\n", err);
        return 1;
    }
    if (job_push(&store, job_image_default(), 1 /* interactive */,
                 err, sizeof(err)) != 0)
    {
        if (err[0] != '\0')
        {
            fprintf(stderr, "error: %s\n", err);
        }
        return 1;
    }
    return 0;
}

int
job_cmd_list(void)
{
    JOB_STORE store;
    JOB *jobs = NULL;
    char err[512] = "";
    int n;
    int i;
    int pending;

    if (job_store_open(&store, job_queue_dir_default(),
                       err, sizeof(err)) != 0)
    {
        fprintf(stderr, "error: %s\n", err);
        return 1;
    }
    n = job_load_all(&store, &jobs, err, sizeof(err));
    if (n < 0)
    {
        fprintf(stderr, "error: %s\n", err);
        return 1;
    }
    if (n == 0)
    {
        printf("queue is empty\n");
        return 0;
    }

    pending = job_compute_states(jobs, n);

    printf("%-6s %-10s %-6s %-6s %-38s %-10s %s\n",
           "ID", "STATE", "FORCE", "PART", "DEST", "SIZE", "SOURCE");
    for (i = 0; i < n; i++)
    {
        JOB_STATE st = (jobs[i].superseded_by != 0) ?
                       JOB_STATE_CONFLICT : (JOB_STATE)jobs[i].stored_state;

        printf("%-6lu %-10s %-6d %-6s %-38s %-10llu %s\n",
               jobs[i].id,
               job_state_name(st),
               jobs[i].force,
               jobs[i].part,
               jobs[i].dst,
               (unsigned long long)jobs[i].size,
               jobs[i].src);
        if (jobs[i].superseded_by != 0)
        {
            printf("       superseded by job %lu\n",
                   jobs[i].superseded_by);
        }
        if (jobs[i].stored_state == JOB_STATE_FAILED &&
            jobs[i].error[0] != '\0')
        {
            printf("       last error: %s\n", jobs[i].error);
        }
    }
    if (pending > 0)
    {
        printf("\n%d destination conflict(s) need resolution "
               "(see 'job push')\n", pending);
    }
    return 0;
}

int
job_cmd_clear(void)
{
    JOB_STORE store;
    char err[512] = "";
    int removed;

    if (job_store_open(&store, job_queue_dir_default(),
                       err, sizeof(err)) != 0)
    {
        fprintf(stderr, "error: %s\n", err);
        return 1;
    }
    removed = job_clear_done(&store, err, sizeof(err));
    if (removed < 0)
    {
        fprintf(stderr, "error: %s\n", err);
        return 1;
    }
    printf("removed %d finished job(s)\n", removed);
    return 0;
}
