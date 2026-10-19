/*
 * job_cli.h - Nebulon deferred job queue tool surface.
 */

#ifndef JOB_CLI_H
#define JOB_CLI_H

#define JOB_TOOL_VERSION "1.0.0"

void job_usage(const char *prog);
int  job_cmd_queue(int force, const char *src, const char *part,
                   const char *dst);
int  job_cmd_push(void);
int  job_cmd_list(void);
int  job_cmd_clear(void);

#endif /* JOB_CLI_H */
