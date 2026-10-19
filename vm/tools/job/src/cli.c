/*
 * cli.c - job command-line surface: usage and argv parsing.
 */

#include "job_cli.h"

#include <stdio.h>
#include <string.h>

void
job_usage(const char *prog)
{
    printf("Nebulon VM Job Queue (job) v" JOB_TOOL_VERSION "\n\n");
    printf("Usage: %s <command> [args]\n\n", prog);
    printf("Commands:\n");
    printf("  queue [--force] <src-abs-path> <EFI|SYSTEM> "
           "<dst-abs-path>\n"
           "                              Stage a job (no image "
           "access at all)\n");
    printf("  push                          Validate the whole plan, "
           "then execute it\n");
    printf("  list                          Show queued jobs and "
           "their states\n");
    printf("  clear                         Remove SUCCEEDED and "
           "FAILED jobs\n");
    printf("  help                          Show this help\n");
    printf("\n");
    printf("Destination identity is (partition, path): the same path "
           "on EFI\n");
    printf("and SYSTEM are different destinations.  Identical content "
           "to the\n");
    printf("same destination is deduplicated; different content "
           "conflicts\n");
    printf("unless exactly one candidate carries --force.  SYSTEM is "
           "never\n");
    printf("formatted and has no filesystem writer, so SYSTEM jobs "
           "are\n");
    printf("reported and left unexecuted by 'job push'.\n");
    printf("\n");
    printf("Queue directory: ./vm/queue  (env NEBVM_QUEUE_DIR)\n");
    printf("Image path     : ./vm/Nebulon.img  (env NEBVM_IMAGE)\n");
}

int
main(int argc, char **argv)
{
    if (argc < 2 || strcmp(argv[1], "help") == 0 ||
        strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)
    {
        job_usage(argv[0]);
        return (argc < 2) ? 1 : 0;
    }

    if (strcmp(argv[1], "queue") == 0)
    {
        int force = 0;
        int idx = 2;

        if (argc > 2 && strcmp(argv[2], "--force") == 0)
        {
            force = 1;
            idx = 3;
        }
        if (argc != idx + 3)
        {
            fprintf(stderr,
                    "error: queue needs <source> <partition> "
                    "<destination>\n");
            job_usage(argv[0]);
            return 1;
        }
        return job_cmd_queue(force, argv[idx], argv[idx + 1],
                             argv[idx + 2]);
    }
    if (strcmp(argv[1], "push") == 0)
    {
        if (argc != 2)
        {
            fprintf(stderr, "error: push takes no arguments\n");
            return 1;
        }
        return job_cmd_push();
    }
    if (strcmp(argv[1], "list") == 0)
    {
        if (argc != 2)
        {
            fprintf(stderr, "error: list takes no arguments\n");
            return 1;
        }
        return job_cmd_list();
    }
    if (strcmp(argv[1], "clear") == 0)
    {
        if (argc != 2)
        {
            fprintf(stderr, "error: clear takes no arguments\n");
            return 1;
        }
        return job_cmd_clear();
    }

    fprintf(stderr, "error: unknown command '%s'\n", argv[1]);
    job_usage(argv[0]);
    return 1;
}
