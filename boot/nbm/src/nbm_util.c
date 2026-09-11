/*
 * ============================================================
 * Nebulon Boot Module
 *
 * File:
 * nbm_util.c
 *
 * Purpose:
 * Import resolution, export lookup, module info,
 * and section lookup.
 *
 * ============================================================
 */

#include "../include/nbm.h"
#include <string.h>


NBM_ERROR_CODE
nbm_resolve_imports(
    NBM_HANDLE *Handle,
    NBM_RESOLVE_FN resolver,
    void *context
)
{
    if(Handle == NULL || resolver == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    if(Handle->header == NULL || Handle->imports == NULL)
    {
        return NBM_SUCCESS;
    }

    uint32_t Count = Handle->header->import_count;
    uint8_t *Base = (uint8_t *)Handle->image;

    for(uint32_t i = 0; i < Count; i++)
    {
        NBM_IMPORT *Imp = &Handle->imports[i];

        if(Imp->library[0] == '\0' || Imp->symbol[0] == '\0')
        {
            return NBM_ERROR_IMPORT_NOT_FOUND;
        }

        uint64_t Addr = resolver(Imp->library, Imp->symbol, context);

        if(Addr == 0)
        {
            return NBM_ERROR_IMPORT_NOT_FOUND;
        }

        Imp->address = (void *)Addr;

        if(Imp->patch_offset < Handle->header->image_size)
        {
            uint8_t *Patch = Base + Imp->patch_offset;

            if(Handle->header->architecture == NBM_ARCH_X86_64)
            {
                *(uint64_t *)Patch = Addr;
            }
            else
            {
                *(uint32_t *)(uintptr_t)Patch = (uint32_t)(Addr & 0xFFFFFFFF);
            }
        }
    }

    return NBM_SUCCESS;
}


uint64_t
nbm_find_export(
    NBM_HANDLE *Handle,
    const char *symbol
)
{
    if(Handle == NULL || symbol == NULL)
    {
        return 0;
    }

    if(Handle->header == NULL || Handle->exports == NULL)
    {
        return 0;
    }

    uint32_t Count = Handle->header->export_count;

    for(uint32_t i = 0; i < Count; i++)
    {
        NBM_EXPORT *Exp = &Handle->exports[i];

        if(strncmp(Exp->symbol, symbol, 64) == 0 &&
           Exp->symbol[63] == '\0')
        {
            return Exp->address;
        }
    }

    return 0;
}


NBM_ERROR_CODE
nbm_get_module_info(
    NBM_HANDLE *Handle,
    NBM_MODULE_INFO *Info
)
{
    if(Handle == NULL || Info == NULL)
    {
        return NBM_ERROR_INVALID_PARAMETER;
    }

    if(Handle->header == NULL)
    {
        return NBM_ERROR_INVALID_HEADER;
    }

    memset(Info, 0, sizeof(NBM_MODULE_INFO));

    NBM_METADATA *Meta = NULL;

    if(Handle->sections != NULL)
    {
        for(uint32_t i = 0; i < Handle->header->section_count; i++)
        {
            if(Handle->sections[i].type == NBM_SECTION_METADATA)
            {
                uint8_t *Base = (uint8_t *)Handle->image;
                Meta = (NBM_METADATA *)(Base + Handle->sections[i].file_offset);
                break;
            }
        }
    }

    if(Meta != NULL)
    {
        memcpy(Info->module_name, Meta->module_name, 63);
        Info->module_name[63] = '\0';
        memcpy(Info->module_version, Meta->module_version, 31);
        Info->module_version[31] = '\0';
        memcpy(Info->compiler, Meta->compiler, 63);
        Info->compiler[63] = '\0';
        memcpy(Info->build_date, Meta->build_date, 31);
        Info->build_date[31] = '\0';
        memcpy(Info->build_time, Meta->build_time, 31);
        Info->build_time[31] = '\0';
        memcpy(Info->target_os, Meta->target_os, 31);
        Info->target_os[31] = '\0';
    }

    Info->section_count    = Handle->header->section_count;
    Info->relocation_count = Handle->header->relocation_count;
    Info->import_count     = Handle->header->import_count;
    Info->export_count     = Handle->header->export_count;
    Info->entry_point      = Handle->header->entry_point;
    Info->preferred_base   = Handle->header->preferred_base;
    Info->flags            = Handle->header->flags;
    memcpy(Info->module_id, Handle->header->module_id.data, 16);

    return NBM_SUCCESS;
}


NBM_SECTION *
nbm_find_section(
    NBM_HANDLE *Handle,
    const char *name
)
{
    if(Handle == NULL || name == NULL)
    {
        return NULL;
    }

    if(Handle->header == NULL || Handle->sections == NULL)
    {
        return NULL;
    }

    for(uint32_t i = 0; i < Handle->header->section_count; i++)
    {
        if(strncmp(Handle->sections[i].name, name, 63) == 0 &&
           Handle->sections[i].name[63] == '\0')
        {
            return &Handle->sections[i];
        }
    }

    return NULL;
}
