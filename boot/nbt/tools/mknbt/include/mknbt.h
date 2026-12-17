/*
 * mknbt.h - private interface between mknbt's cli.c and mknbt.c.
 *
 * The command enum, the parsed CLI context and the command
 * implementations - nothing else is shared between the two files.
 */

#ifndef MKNBT_H
#define MKNBT_H

#include "nbt.h"

/*
 * ------------------------------------------------------------
 * Command identifiers
 * ------------------------------------------------------------
 */

typedef enum
{

    COMMAND_UNKNOWN = 0,

    COMMAND_CREATE,

    COMMAND_ADD,

    COMMAND_REMOVE,

    COMMAND_UPDATE,

    COMMAND_LIST,
    COMMAND_IMPORT

} COMMAND;

/*
 * ------------------------------------------------------------
 * CLI context
 * ------------------------------------------------------------
 */

typedef struct
{

    COMMAND command;

    const char *file;
    const char *source;
    const char *name;

    const char *nbm;

    const char *disk;

    const char *guid;

    uint32_t partition_id;

    uint32_t index;

    uint32_t flags;

    int32_t priority;

    uint8_t has_priority;

    uint8_t has_partition_id;

    uint8_t has_guid;

} CLI_CONTEXT;

/*
 * Command implementations (defined in src/mknbt.c, dispatched by
 * cli.c's main).
 */
int command_create(CLI_CONTEXT *context);
int command_add(CLI_CONTEXT *context);
int command_remove(CLI_CONTEXT *context);
int command_update(CLI_CONTEXT *context);
int command_list(CLI_CONTEXT *context);
int command_import(CLI_CONTEXT *context);

#endif /* MKNBT_H */
