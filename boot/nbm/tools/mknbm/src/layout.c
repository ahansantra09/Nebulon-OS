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
       strncmp(name, ".rodata.", 8) == 0 ||
       strncmp(name, ".eh_frame", 9) == 0 ||
       strncmp(name, ".note", 5) == 0)
    {
        return NBM_SECTION_RODATA;
    }

    if(strcmp(name, ".data") == 0 ||
       strncmp(name, ".data.", 6) == 0 ||
       strcmp(name, ".got") == 0 ||
       strcmp(name, ".got.plt") == 0 ||
       strcmp(name, ".tdata") == 0)
    {
        return NBM_SECTION_DATA;
    }

    /*
     * Anything else that is SHF_ALLOC is ordinary data.
     *
     * It is deliberately NOT classified as NBM_SECTION_METADATA:
     * that type is reserved for the single synthetic 512-byte
     * descriptor block appended below, and nbm_get_module_info()
     * picks the first METADATA section it sees. Misclassifying
     * .init_array / .ctors / etc. as metadata would hand
     * arbitrary linker output to code that treats it as strings.
     */
    return NBM_SECTION_DATA;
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

    Context->image.elf_section_count = count;

    return MKNBM_SUCCESS;
}


/*
 * Append the two synthetic descriptor blocks that boot/spec.md
 * §3.11 and §3.12 place before the section data. They are
 * described by section-table entries whose file_offset is filled
 * in once the table region is laid out.
 */
static MKNBM_ERROR
append_descriptor_sections(
    MKNBM_CONTEXT *Context
)
{
    uint32_t base   = Context->image.section_count;
    uint32_t total  = base + 2;
    NBM_SECTION *sections;
    NBM_SECTION *meta;
    NBM_SECTION *sig;

    if(total > NBM_MAX_SECTIONS)
        return MKNBM_ERROR_UNSUPPORTED;

    sections = NBM_REALLOC(
        Context->image.sections,
        sizeof(NBM_SECTION) * total
    );

    if(sections == NULL)
        return MKNBM_ERROR_OUT_OF_MEMORY;

    Context->image.sections      = sections;
    Context->image.section_count = total;

    /* elf_section_count stays at `base`: the writers that copy
     * ELF payload bytes must not touch these two. */

    meta = &sections[base];
    memset(meta, 0, sizeof(*meta));
    strncpy(meta->name, ".nbmmeta", sizeof(meta->name) - 1);
    meta->type        = NBM_SECTION_METADATA;
    meta->flags       = NBM_SECTION_READ;
    meta->file_size   = NBM_METADATA_SIZE;
    meta->memory_size = NBM_METADATA_SIZE;
    meta->alignment   = 8;

    sig = &sections[base + 1];
    memset(sig, 0, sizeof(*sig));
    strncpy(sig->name, ".nbmsig", sizeof(sig->name) - 1);
    sig->type        = NBM_SECTION_SIGNATURE;
    sig->flags       = NBM_SECTION_READ;
    sig->file_size   = NBM_SIGNATURE_SIZE;
    sig->memory_size = NBM_SIGNATURE_SIZE;
    sig->alignment   = 8;

    return MKNBM_SUCCESS;
}

static int
elf_address_to_image_offset(
    MKNBM_CONTEXT *Context,
    uint64_t address,
    uint64_t *offset,
    uint32_t *section_index
)
{
    /*
     * Only the ELF-derived sections have virtual addresses. The
     * synthetic METADATA / SIGNATURE descriptors sit at VA 0 and
     * must never swallow a genuine address-0 lookup.
     */
    for(uint32_t i = 0;
        i < Context->image.elf_section_count;
        i++)
    {
        NBM_SECTION *Section = &Context->image.sections[i];
        uint64_t start = Section->virtual_address;
        uint64_t end = start + Section->memory_size;

        if(Section->memory_size == 0)
            continue;

        if(address >= start &&
           address < end)
        {
            *offset =
                Section->file_offset +
                (address - start);

            if(section_index != NULL)
            {
                *section_index = i;
            }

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

    /*
     * Only ELF-derived sections participate: the synthetic
     * descriptor blocks have no virtual address and their
     * file_offset is assigned directly from the table layout.
     */
    if(Context->image.elf_section_count == 0)
        return;

    min_address = Context->image.sections[0].virtual_address;

    for(uint32_t i = 1;
        i < Context->image.elf_section_count;
        i++)
    {
        if(Context->image.sections[i].virtual_address < min_address)
            min_address = Context->image.sections[i].virtual_address;
    }

    base = min_address - *offset;
    Context->image.preferred_base = base;

    for(uint32_t i = 0;
        i < Context->image.elf_section_count;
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
    uint32_t section_index;

    if(!elf_address_to_image_offset(
            Context,
            Context->elf.header.e_entry,
            &mapped,
            NULL))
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
                &mapped,
                &section_index))
        {
            return MKNBM_ERROR_INVALID_ELF;
        }

        Context->elf.relocations[i].offset  = mapped;

        /*
         * Record which NBM section the fixup touches. The value
         * stashed by the ELF reader was the ELF section index;
         * this is the real NBM section-table index.
         */
        Context->elf.relocations[i].section = section_index;
    }

    for(uint32_t i = 0;
        i < Context->elf.export_count;
        i++)
    {
        if(!elf_address_to_image_offset(
                Context,
                Context->elf.exports[i].address,
                &mapped,
                NULL))
        {
            return MKNBM_ERROR_INVALID_ELF;
        }

        Context->elf.exports[i].address = mapped;
    }

    /*
     * Imports: convert each patch site's virtual address into an
     * image file offset. A VA of 0 means "no in-image patch site
     * was found", which stays 0 — nbm_resolve_imports() treats
     * that as resolve-only and never writes through it.
     */
    for(uint32_t i = 0;
        i < Context->elf.import_count;
        i++)
    {
        uint64_t va = Context->elf.import_patch_vas[i];

        if(va == 0)
        {
            Context->elf.imports[i].patch_offset = 0;
            continue;
        }

        if(!elf_address_to_image_offset(Context, va, &mapped, NULL))
        {
            return MKNBM_ERROR_INVALID_ELF;
        }

        Context->elf.imports[i].patch_offset = mapped;
    }

    return MKNBM_SUCCESS;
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

    Result = append_descriptor_sections(Context);
    if(Result != MKNBM_SUCCESS)
        return Result;

    /*
     * boot/spec.md §3.1 — every descriptor table precedes the
     * section data so a loader can parse the whole module without
     * touching the payload region:
     *
     *   header | section table | relocations | imports | exports
     *   | metadata (512) | signature (520) | --4096-- | section data
     */
    offset = sizeof(NBM_HEADER);

    /* Section table. */
    offset = align_up(offset, 16);

    Context->image.section_table_offset = offset;

    offset +=
        Context->image.section_count *
        sizeof(NBM_SECTION);

    /* Relocation table. */
    if(Context->elf.relocation_count != 0)
    {
        offset = align_up(offset, 16);

        Context->image.relocation_offset = offset;

        offset +=
            Context->elf.relocation_count *
            sizeof(NBM_RELOCATION);
    }

    /* Import table. */
    if(Context->elf.import_count != 0)
    {
        offset = align_up(offset, 16);

        Context->image.import_offset = offset;

        offset +=
            Context->elf.import_count *
            sizeof(NBM_IMPORT);
    }

    /* Export table. */
    if(Context->elf.export_count != 0)
    {
        offset = align_up(offset, 16);

        Context->image.export_offset = offset;

        offset +=
            Context->elf.export_count *
            sizeof(NBM_EXPORT);
    }

    /* Metadata descriptor block. */
    offset = align_up(offset, 8);

    Context->image.metadata_offset = offset;

    offset += NBM_METADATA_SIZE;

    /* Signature descriptor block. */
    offset = align_up(offset, 8);

    Context->image.signature_offset = offset;

    offset += NBM_SIGNATURE_SIZE;

    /*
     * Publish the descriptor blocks' file offsets into their
     * section-table entries.
     */
    {
        uint32_t metaIndex = Context->image.elf_section_count;
        uint32_t sigIndex  = metaIndex + 1;

        Context->image.sections[metaIndex].file_offset =
            Context->image.metadata_offset;

        Context->image.sections[sigIndex].file_offset =
            Context->image.signature_offset;
    }

    /*
     * Section payload, page aligned.
     */

    offset = align_up(offset, 4096);

    layout_sections(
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
