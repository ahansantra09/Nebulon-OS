/*
 * ncfg_ini.c - INI File Parser for NCFG
 *
 * Parses human-readable .ini format into NCFG in-memory structure.
 *
 * Nebulon Engineering Standard - Phase 1.60
 */

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>

#include "../include/ncfg.h"


/* ================================================================
 * INTERNAL HELPERS
 * ================================================================ */

static char *
ncfg_trim(
    char *str
)
{
    char *end = NULL;

    if(str == NULL)
    {
        return NULL;
    }

    /* Trim leading whitespace */
    while(isspace((unsigned char)*str))
    {
        str++;
    }

    if(*str == '\0')
    {
        return str;
    }

    /* Trim trailing whitespace */
    end = str + strlen(str) - 1;
    while(end > str && isspace((unsigned char)*end))
    {
        end--;
    }

    *(end + 1) = '\0';

    return str;
}


static uint8_t
ncfg_is_comment(
    char *line
)
{
    char *trimmed = ncfg_trim(line);

    if(trimmed == NULL || *trimmed == '\0')
    {
        return 1;
    }

    if(*trimmed == ';' || *trimmed == '#')
    {
        return 1;
    }

    return 0;
}


static uint8_t
ncfg_is_section(
    char *line
)
{
    char *trimmed = ncfg_trim(line);

    if(trimmed == NULL)
    {
        return 0;
    }

    if(*trimmed == '[')
    {
        return 1;
    }

    return 0;
}


static NCFG_ERROR_CODE
ncfg_parse_section_name(
    char *line,
    char **name,
    uint16_t *name_length
)
{
    char *trimmed = NULL;
    char *start = NULL;
    char *end = NULL;
    size_t len = 0;

    if(line == NULL || name == NULL || name_length == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    trimmed = ncfg_trim(line);

    /* Find [ */
    start = strchr(trimmed, '[');
    if(start == NULL)
    {
        return NCFG_ERROR_INVALID_FORMAT;
    }

    start++;

    /* Find ] */
    end = strchr(start, ']');
    if(end == NULL)
    {
        return NCFG_ERROR_INVALID_FORMAT;
    }

    /* Extract name */
    len = (size_t)(end - start);

    *name = (char *)malloc(len + 1);
    if(*name == NULL)
    {
        return NCFG_ERROR_OUT_OF_MEMORY;
    }

    memcpy(*name, start, len);
    (*name)[len] = '\0';

    *name_length = (uint16_t)len;

    return NCFG_SUCCESS;
}


static NCFG_ERROR_CODE
ncfg_parse_key_value(
    char *line,
    char **key,
    uint16_t *key_length,
    char **value,
    uint16_t *value_length
)
{
    char *trimmed = NULL;
    char *eq = NULL;
    char *k_start = NULL;
    char *k_end = NULL;
    char *v_start = NULL;
    char *v_end = NULL;
    size_t k_len = 0;
    size_t v_len = 0;

    if(line == NULL || key == NULL || key_length == NULL ||
       value == NULL || value_length == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    trimmed = ncfg_trim(line);

    /* Find equals sign */
    eq = strchr(trimmed, '=');
    if(eq == NULL)
    {
        return NCFG_ERROR_INVALID_FORMAT;
    }

    /* Extract key */
    k_start = trimmed;
    k_end = eq - 1;

    /* Trim key */
    while(k_end > k_start && isspace((unsigned char)*k_end))
    {
        k_end--;
    }

    k_len = (size_t)(k_end - k_start + 1);

    if(k_len == 0)
    {
        return NCFG_ERROR_INVALID_KEY;
    }

    *key = (char *)malloc(k_len + 1);
    if(*key == NULL)
    {
        return NCFG_ERROR_OUT_OF_MEMORY;
    }

    memcpy(*key, k_start, k_len);
    (*key)[k_len] = '\0';
    *key_length = (uint16_t)k_len;

    /* Extract value */
    v_start = eq + 1;
    v_end = trimmed + strlen(trimmed) - 1;

    /* Trim value */
    while(v_start <= v_end && isspace((unsigned char)*v_start))
    {
        v_start++;
    }

    while(v_end > v_start && isspace((unsigned char)*v_end))
    {
        v_end--;
    }

    v_len = (size_t)(v_end - v_start + 1);

    *value = (char *)malloc(v_len + 1);
    if(*value == NULL)
    {
        free(*key);
        *key = NULL;
        return NCFG_ERROR_OUT_OF_MEMORY;
    }

    memcpy(*value, v_start, v_len);
    (*value)[v_len] = '\0';
    *value_length = (uint16_t)v_len;

    return NCFG_SUCCESS;
}


/* ================================================================
 * INI PARSER
 * ================================================================ */

NCFG_ERROR_CODE
ncfg_from_ini(
    NCFG_HANDLE **handle,
    const char *ini_content,
    size_t ini_length
)
{
    NCFG_HANDLE *h = NULL;
    NCFG_ERROR_CODE result = NCFG_SUCCESS;
    char *buffer = NULL;
    char *line = NULL;
    char *current_section = NULL;
    char *ptr = NULL;
    char *nl = NULL;

    if(handle == NULL || ini_content == NULL || ini_length == 0)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    /* Create new handle */
    result = ncfg_create(&h);
    if(result != NCFG_SUCCESS)
    {
        return result;
    }

    /* Make a mutable copy */
    buffer = (char *)malloc(ini_length + 1);
    if(buffer == NULL)
    {
        ncfg_close(h);
        return NCFG_ERROR_OUT_OF_MEMORY;
    }

    memcpy(buffer, ini_content, ini_length);
    buffer[ini_length] = '\0';

    /* Parse line by line */
    ptr = buffer;

    while(*ptr != '\0')
    {
        line = ptr;

        /* Find end of line */
        nl = strchr(ptr, '\n');
        if(nl != NULL)
        {
            *nl = '\0';
            ptr = nl + 1;
        }
        else
        {
            ptr = ptr + strlen(ptr);
        }

        /* Remove carriage return */
        {
            size_t len = strlen(line);
            if(len > 0 && line[len - 1] == '\r')
            {
                line[len - 1] = '\0';
            }
        }

        /* Skip empty lines and comments */
        if(ncfg_is_comment(line) || ncfg_trim(line)[0] == '\0')
        {
            continue;
        }

        /* Section header */
        if(ncfg_is_section(line))
        {
            char *name = NULL;
            uint16_t name_len = 0;

            result = ncfg_parse_section_name(line, &name, &name_len);
            if(result != NCFG_SUCCESS)
            {
                free(buffer);
                ncfg_close(h);
                return result;
            }

            /* Add section */
            result = ncfg_add_section(h, name);
            if(result != NCFG_SUCCESS)
            {
                free(name);
                free(buffer);
                ncfg_close(h);
                return result;
            }

            free(name);

            current_section = h->table->sections[h->table->section_count - 1].name;
            continue;
        }

        /* Key-value pair */
        if(current_section != NULL)
        {
            char *key = NULL;
            uint16_t key_len = 0;
            char *value = NULL;
            uint16_t value_len = 0;

            result = ncfg_parse_key_value(
                line, &key, &key_len, &value, &value_len
            );

            if(result != NCFG_SUCCESS)
            {
                /* Skip malformed lines */
                continue;
            }

            result = ncfg_set_value(h, current_section, key, value);

            free(key);
            free(value);

            if(result != NCFG_SUCCESS)
            {
                free(buffer);
                ncfg_close(h);
                return result;
            }
        }
    }

    free(buffer);

    /* Update header counts */
    h->table->header.section_count = h->table->section_count;
    h->table->header.key_count = h->table->key_count;

    *handle = h;

    return NCFG_SUCCESS;
}


/* ================================================================
 * INI WRITER
 * ================================================================ */

NCFG_ERROR_CODE
ncfg_to_ini(
    NCFG_HANDLE *handle,
    char *buffer,
    size_t buffer_size,
    size_t *bytes_written
)
{
    size_t pos = 0;
    uint32_t i = 0;
    uint32_t j = 0;

    if(handle == NULL || handle->table == NULL ||
       buffer == NULL || buffer_size == 0 || bytes_written == NULL)
    {
        return NCFG_ERROR_INVALID_PARAMETER;
    }

    *bytes_written = 0;

    for(i = 0; i < handle->table->section_count; i++)
    {
        NCFG_SECTION_DATA *section = &handle->table->sections[i];
        size_t needed = 0;

        /* Section header: [name]\n */
        needed = strlen(section->name) + 4;

        if(pos + needed >= buffer_size)
        {
            return NCFG_ERROR_BUFFER_TOO_SMALL;
        }

        pos += (size_t)snprintf(buffer + pos, buffer_size - pos, "[%s]\n", section->name);

        /* Key-value pairs */
        for(j = 0; j < section->entry_count; j++)
        {
            NCFG_ENTRY *entry = &section->entries[j];

            /* key = value\n */
            needed = strlen(entry->key) + strlen(entry->value) + 4;

            if(pos + needed >= buffer_size)
            {
                return NCFG_ERROR_BUFFER_TOO_SMALL;
            }

            pos += (size_t)snprintf(
                buffer + pos, buffer_size - pos, "%s = %s\n",
                entry->key, entry->value
            );
        }

        /* Blank line between sections */
        if(i < handle->table->section_count - 1)
        {
            if(pos + 1 >= buffer_size)
            {
                return NCFG_ERROR_BUFFER_TOO_SMALL;
            }

            buffer[pos++] = '\n';
        }
    }

    *bytes_written = pos;

    return NCFG_SUCCESS;
}
