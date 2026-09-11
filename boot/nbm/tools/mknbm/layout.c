/*
=============================================================
Nebulon Module Builder

File:
layout.c

Purpose:
Calculate final NBM image layout.

Does not write image data.
Only computes offsets and final size.

=============================================================
*/

#include "internal.h"
#include "memory.h"


/*
---------------------------------------
Align value upwards
---------------------------------------
*/
static uint64_t
align_up(
    uint64_t value,
    uint64_t alignment
)
{
    if(alignment == 0)
        return value;

    return
        (value + alignment - 1)
        &
        ~(alignment - 1);
}

static const char *
elf_section_name(
    MKNBM_ELF *image,
    uint32_t index
)
{
    Elf64_Shdr *strings;

    if(image == NULL ||
       image->buffer == NULL ||
       image->sections == NULL ||
       index >= image->section_count ||
       image->header.e_shstrndx >= image->section_count)
    {
        return "";
    }

    strings =
        &image->sections[image->header.e_shstrndx];

    if(image->sections[index].sh_name >= strings->sh_size)
        return "";

    return
        (const char *)image->buffer +
        strings->sh_offset +
        image->sections[index].sh_name;
}

static uint32_t
nbm_section_type(
    const char *name,
    Elf64_Shdr *section
)
{
    if(section->sh_type == SHT_NOBITS)
        return NBM_SECTION_BSS;

    if(strcmp(name, ".text") == 0)
        return NBM_SECTION_TEXT;

    if(strcmp(name, ".rodata") == 0 ||
       strncmp(name, ".eh_frame", 9) == 0 ||
       strncmp(name, ".note", 5) == 0)
    {
        return NBM_SECTION_RODATA;
    }

    if(strcmp(name, ".data") == 0)
        return NBM_SECTION_DATA;

    return NBM_SECTION_METADATA;
}

static uint32_t
nbm_section_flags(
    Elf64_Shdr *section
)
{
    uint32_t flags = NBM_SECTION_ALLOCATE;

    flags |= NBM_SECTION_READ;

    if((section->sh_flags & SHF_WRITE) != 0)
        flags |= NBM_SECTION_WRITE;

    if((section->sh_flags & SHF_EXECINSTR) != 0)
        flags |= NBM_SECTION_EXECUTE;

    return flags;
}

static MKNBM_ERROR
build_section_table(
    MKNBM_CONTEXT *Context
)
{
    uint32_t count = 0;

    for(uint32_t i = 0;
        i < Context->elf.section_count;
        i++)
    {
        Elf64_Shdr *section = &Context->elf.sections[i];

        if((section->sh_flags & SHF_ALLOC) == 0 ||
           section->sh_size == 0)
        {
            continue;
        }

        count++;
    }

    if(count > NBM_MAX_SECTIONS)
        return MKNBM_ERROR_UNSUPPORTED;

    Context->image.section_count = count;

    if(count == 0)
        return MKNBM_SUCCESS;

    Context->image.sections =
        NBM_MALLOC(sizeof(NBM_SECTION) * count);

    Context->image.elf_section_indices =
        NBM_MALLOC(sizeof(uint32_t) * count);

    if(Context->image.sections == NULL ||
       Context->image.elf_section_indices == NULL)
    {
        return MKNBM_ERROR_OUT_OF_MEMORY;
    }

    memset(
        Context->image.sections,
        0,
        sizeof(NBM_SECTION) * count
    );

    count = 0;

    for(uint32_t i = 0;
        i < Context->elf.section_count;
        i++)
    {
        Elf64_Shdr *ElfSection = &Context->elf.sections[i];
        NBM_SECTION *Section;
        const char *name;
        uint64_t alignment;

        if((ElfSection->sh_flags & SHF_ALLOC) == 0 ||
           ElfSection->sh_size == 0)
        {
            continue;
        }

        Section = &Context->image.sections[count];
        name = elf_section_name(&Context->elf, i);

        strncpy(
            Section->name,
            name,
            sizeof(Section->name) - 1
        );

        alignment = ElfSection->sh_addralign;
        if(alignment == 0)
            alignment = 1;

        Section->type = nbm_section_type(name, ElfSection);
        Section->flags = nbm_section_flags(ElfSection);
        Section->virtual_address = ElfSection->sh_addr;
        Section->memory_size = ElfSection->sh_size;
        Section->alignment = alignment;

        if(ElfSection->sh_type != SHT_NOBITS)
            Section->file_size = ElfSection->sh_size;

        Context->image.elf_section_indices[count] = i;
        count++;
    }

    return MKNBM_SUCCESS;
}

static int
elf_address_to_image_offset(
    MKNBM_CONTEXT *Context,
    uint64_t address,
    uint64_t *offset
)
{
    for(uint32_t i = 0;
        i < Context->image.section_count;
        i++)
    {
        NBM_SECTION *Section = &Context->image.sections[i];
        uint64_t start = Section->virtual_address;
        uint64_t end = start + Section->memory_size;

        if(address >= start &&
           address < end)
        {
            *offset =
                Section->file_offset +
                (address - start);

            return 1;
        }
    }

    return 0;
}


/*
---------------------------------------
Layout ELF sections
---------------------------------------
*/
static void
layout_sections(
    MKNBM_CONTEXT *Context,
    uint64_t *offset
)
{
    uint64_t base;
    uint64_t min_address;

    Context->image.section_offset = *offset;

    if(Context->image.section_count == 0)
        return;

    min_address = Context->image.sections[0].virtual_address;

    for(uint32_t i = 1;
        i < Context->image.section_count;
        i++)
    {
        if(Context->image.sections[i].virtual_address < min_address)
            min_address = Context->image.sections[i].virtual_address;
    }

    base = min_address - *offset;
    Context->image.preferred_base = base;

    for(uint32_t i = 0;
        i < Context->image.section_count;
        i++)
    {
        NBM_SECTION *Section =
            &Context->image.sections[i];

        Section->file_offset =
            Section->virtual_address - base;

        if(Section->file_offset + Section->memory_size > *offset)
        {
            *offset =
                Section->file_offset +
                Section->memory_size;
        }
    }
}

static MKNBM_ERROR
fixup_address_based_tables(
    MKNBM_CONTEXT *Context
)
{
    uint64_t mapped;

    if(!elf_address_to_image_offset(
            Context,
            Context->elf.header.e_entry,
            &mapped))
    {
        return MKNBM_ERROR_INVALID_ELF;
    }

    Context->image.entry_offset = mapped;

    for(uint32_t i = 0;
        i < Context->elf.relocation_count;
        i++)
    {
        if(!elf_address_to_image_offset(
                Context,
                Context->elf.relocations[i].offset,
                &mapped))
        {
            return MKNBM_ERROR_INVALID_ELF;
        }

        Context->elf.relocations[i].offset = mapped;
    }

    for(uint32_t i = 0;
        i < Context->elf.export_count;
        i++)
    {
        if(!elf_address_to_image_offset(
                Context,
                Context->elf.exports[i].address,
                &mapped))
        {
            return MKNBM_ERROR_INVALID_ELF;
        }

        Context->elf.exports[i].address = mapped;
    }

    return MKNBM_SUCCESS;
}


/*
---------------------------------------
Layout relocations
---------------------------------------
*/
static void
layout_relocations(
    MKNBM_CONTEXT *Context,
    uint64_t *offset
)
{
    if(Context->elf.relocation_count == 0)
        return;


    *offset =
        align_up(
            *offset,
            16
        );


    Context->image.relocation_offset =
        *offset;


    *offset +=
        Context->elf.relocation_count *
        sizeof(NBM_RELOCATION);
}


/*
---------------------------------------
Layout imports
---------------------------------------
*/
static void
layout_imports(
    MKNBM_CONTEXT *Context,
    uint64_t *offset
)
{
    if(Context->elf.import_count == 0)
        return;


    *offset =
        align_up(
            *offset,
            16
        );


    Context->image.import_offset =
        *offset;


    *offset +=
        Context->elf.import_count *
        sizeof(NBM_IMPORT);
}


/*
---------------------------------------
Layout exports
---------------------------------------
*/
static void
layout_exports(
    MKNBM_CONTEXT *Context,
    uint64_t *offset
)
{
    if(Context->elf.export_count == 0)
        return;


    *offset =
        align_up(
            *offset,
            16
        );


    Context->image.export_offset =
        *offset;


    *offset +=
        Context->elf.export_count *
        sizeof(NBM_EXPORT);
}


/*
---------------------------------------
Layout strings
---------------------------------------
*/
static void
layout_strings(
    MKNBM_CONTEXT *Context,
    uint64_t *offset
)
{
    (void)Context;
    (void)offset;
}


/*
---------------------------------------
Calculate complete image
---------------------------------------
*/
MKNBM_ERROR
mknbm_layout_image(
    MKNBM_CONTEXT *Context
)
{
    uint64_t offset;
    MKNBM_ERROR Result;

    if(Context == NULL)
    {
        return MKNBM_ERROR_INVALID_PARAMETER;
    }

    Result = build_section_table(Context);
    if(Result != MKNBM_SUCCESS)
        return Result;

    offset = sizeof(NBM_HEADER);

    /*
     * Reserve space for section table.
     */

    offset =
        align_up(
            offset,
            16
        );

    Context->image.section_table_offset =
        offset;

    offset +=
        Context->image.section_count *
        sizeof(NBM_SECTION);

    /*
     * Begin image payload.
     */

    offset =
        align_up(
            offset,
            4096
        );

    layout_sections(
        Context,
        &offset
    );

    layout_relocations(
        Context,
        &offset
    );

    layout_imports(
        Context,
        &offset
    );

    layout_exports(
        Context,
        &offset
    );

    layout_strings(
        Context,
        &offset
    );

    Result = fixup_address_based_tables(Context);
    if(Result != MKNBM_SUCCESS)
        return Result;

    Context->image.size =
        align_up(
            offset,
            4096
        );

    return MKNBM_SUCCESS;
}
