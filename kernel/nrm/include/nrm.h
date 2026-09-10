/*
 * ============================================================
 * NRM (Nebulon Relocatable Module) - Public API
 *
 * This header defines the public API for loading, validating,
 * relocating, and resolving symbols in NRM modules at runtime.
 *
 * Usage:
 *   NRM_HANDLE handle;
 *   nrm_open(&handle, image_data, image_size);
 *   nrm_load(&handle);
 *   nrm_resolve_all_imports(&handle, resolver_func);
 *   nrm_init(&handle);      // call init function if present
 *   // ... use exported symbols ...
 *   nrm_fini(&handle);      // call fini function if present
 *   nrm_close(&handle);
 *
 * Specification: NRM v1.0
 * ============================================================
 */

#ifndef NRM_H
#define NRM_H

#include "nrm_types.h"
#include "nrm_format.h"
#include "nrm_error.h"

/*
 * Runtime handle for a loaded NRM module.
 *
 * All pointers reference into the loaded image buffer.
 * The handle does NOT own the image memory — the caller
 * is responsible for allocating and freeing it.
 */
typedef struct {
    void                *image;              /* Base address of loaded image */
    size_t               image_size;         /* Total size of the image */
    NRM_HEADER          *header;             /* Pointer to parsed header */
    NRM_SECTION         *sections;           /* Pointer to section table */
    NRM_RELOCATION      *relocations;        /* Pointer to relocation table */
    NRM_IMPORT          *imports;            /* Pointer to import table */
    NRM_EXPORT          *exports;            /* Pointer to export table */
    NRM_DEPENDENCY      *dependencies;       /* Pointer to dependency table */
    uint32_t             section_count;       /* Cached section count */
    uint32_t             relocation_count;    /* Cached relocation count */
    uint32_t             import_count;        /* Cached import count */
    uint32_t             export_count;        /* Cached export count */
    uint32_t             dependency_count;    /* Cached dependency count */
    uint64_t             base_address;        /* Actual load address */
    uint32_t             flags;              /* Loader state flags */
} NRM_HANDLE;

/*
 * Import resolver callback type.
 *
 * The loader calls this function for each unresolved import.
 * The resolver must return the address of the requested symbol,
 * or 0 if not found.
 *
 *   library  - name of the module providing the symbol
 *   symbol   - name of the symbol to resolve
 *   context  - user-provided context pointer
 *
 * Returns: address of the symbol, or 0 if not found
 */
typedef uint64_t (*NRM_IMPORT_RESOLVER)(
    const char *library,
    const char *symbol,
    void *context
);

/*
 * Loader state flags
 */
#define NRM_STATE_OPENED        0x01
#define NRM_STATE_PARSED        0x02
#define NRM_STATE_VALIDATED     0x04
#define NRM_STATE_RELOCATED     0x08
#define NRM_STATE_RESOLVED      0x10
#define NRM_STATE_INITIALIZED   0x20

/*
 * ============================================================
 * Core API
 * ============================================================
 */

/*
 * Initialize a handle from a memory-resident NRM image.
 * Does not copy the data — the caller must keep it valid.
 */
NRM_ERROR_CODE nrm_open(NRM_HANDLE *handle, void *image, size_t image_size);

/*
 * Tear down a handle. Does not free image memory.
 */
void nrm_close(NRM_HANDLE *handle);

/*
 * Parse all table pointers from the header offsets.
 */
NRM_ERROR_CODE nrm_parse(NRM_HANDLE *handle);

/*
 * Validate magic, version, architecture, and bounds.
 */
NRM_ERROR_CODE nrm_validate(NRM_HANDLE *handle);

/*
 * Apply position-dependent relocations.
 * LoadAddress is the actual address where the image was loaded.
 */
NRM_ERROR_CODE nrm_apply_relocations(NRM_HANDLE *handle, uint64_t load_address);

/*
 * Resolve all imports using the provided callback.
 * For each import, calls resolver(library, symbol, context) and
 * patches the image with the returned address.
 */
NRM_ERROR_CODE nrm_resolve_all_imports(
    NRM_HANDLE *handle,
    NRM_IMPORT_RESOLVER resolver,
    void *context
);

/*
 * Full load sequence: validate -> parse -> checksum -> signature -> relocate.
 * Import resolution is separate (requires a resolver callback).
 */
NRM_ERROR_CODE nrm_load(NRM_HANDLE *handle);

/*
 * ============================================================
 * Checksum and Signature
 * ============================================================
 */

/*
 * Verify the CRC64 checksum of the image.
 * Returns NRM_SUCCESS if no checksum is set (unchecked).
 */
NRM_ERROR_CODE nrm_checksum(NRM_HANDLE *handle);

/*
 * Verify the cryptographic signature.
 * Returns NRM_SUCCESS if the module is not signed.
 */
NRM_ERROR_CODE nrm_verify_signature(NRM_HANDLE *handle);

/*
 * ============================================================
 * Init / Fini
 * ============================================================
 */

/*
 * Call the module's init function (if present).
 * Should be called after load and import resolution.
 * Prototype: int init(void)
 * Returns 0 on success, nonzero on failure.
 */
NRM_ERROR_CODE nrm_init(NRM_HANDLE *handle);

/*
 * Call the module's fini function (if present).
 * Should be called before unloading.
 * Prototype: void fini(void)
 */
NRM_ERROR_CODE nrm_fini(NRM_HANDLE *handle);

/*
 * Execute a loaded NRM module.
 * For library modules, this calls the init function.
 * context is reserved for future use (pass NULL).
 */
NRM_ERROR_CODE nrm_execute(NRM_HANDLE *handle, void *context);

/*
 * ============================================================
 * Symbol Lookup
 * ============================================================
 */

/*
 * Find an export by name. Returns the address relative to
 * the module's base address, or 0 if not found.
 */
uint64_t nrm_find_export(NRM_HANDLE *handle, const char *symbol_name);

/*
 * Find an export by name and return the full absolute address.
 * Returns 0 if not found.
 */
uint64_t nrm_resolve_export(NRM_HANDLE *handle, const char *symbol_name);

/*
 * ============================================================
 * Builder API (implemented in mknrm tool)
 * ============================================================
 */

/*
 * Build an NRM file from an ELF relocatable object.
 * Input: ELF relocatable (.o) file
 * Output: NRM module file
 */
NRM_ERROR_CODE nrm_build(const char *input_elf, const char *output_nrm);

/*
 * ============================================================
 * Utility
 * ============================================================
 */

/*
 * Get human-readable string for an error code.
 */
const char *nrm_error_string(NRM_ERROR_CODE code);

#endif /* NRM_H */
