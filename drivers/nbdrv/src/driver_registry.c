#include "nbdrv.h"
#include "nbdrv_internal.h"
#include <stdlib.h>
#include <string.h>

NB_STATUS nb_driver_registry_create(NB_DRIVER_REGISTRY **out, uint32_t max_entries) {
    if (!out) return NB_STATUS_INVALID_PARAMETER;
    NB_DRIVER_REGISTRY *reg = calloc(1, sizeof(NB_DRIVER_REGISTRY));
    if (!reg) return NB_STATUS_INSUFFICIENT_RESOURCES;
    if (max_entries == 0) max_entries = 128;
    reg->entries = NULL;
    reg->count = 0;
    reg->max_entries = max_entries;
    nb_lock_init(&reg->lock);
    *out = reg;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_driver_registry_destroy(NB_DRIVER_REGISTRY *registry) {
    if (!registry) return NB_STATUS_INVALID_PARAMETER;
    NB_DRIVER_REGISTRY_ENTRY *entry = registry->entries;
    while (entry) {
        NB_DRIVER_REGISTRY_ENTRY *next = entry->next;
        free(entry);
        entry = next;
    }
    free(registry);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_driver_registry_add(NB_DRIVER_REGISTRY *registry, NB_DRIVER_OBJECT *driver) {
    if (!registry || !driver) return NB_STATUS_INVALID_PARAMETER;
    if (registry->count >= registry->max_entries) return NB_STATUS_INSUFFICIENT_RESOURCES;

    NB_DRIVER_REGISTRY_ENTRY *ent = calloc(1, sizeof(NB_DRIVER_REGISTRY_ENTRY));
    if (!ent) return NB_STATUS_INSUFFICIENT_RESOURCES;

    ent->driver = driver;
    nb_strncpy(ent->name, driver->name, 63);
    ent->version_major = driver->version_major;
    ent->version_minor = driver->version_minor;
    ent->role = driver->role;
    ent->loaded = 1;
    ent->initialized = driver->started;
    ent->use_count = 0;

    nb_lock_acquire(&registry->lock);
    ent->next = registry->entries;
    registry->entries = ent;
    registry->count++;
    nb_lock_release(&registry->lock);

    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_driver_registry_remove(NB_DRIVER_REGISTRY *registry, const char *name) {
    if (!registry || !name) return NB_STATUS_INVALID_PARAMETER;
    nb_lock_acquire(&registry->lock);
    NB_DRIVER_REGISTRY_ENTRY **pp = &registry->entries;
    while (*pp) {
        if (nb_strncmp((*pp)->name, name, 64) == 0) {
            NB_DRIVER_REGISTRY_ENTRY *del = *pp;
            *pp = del->next;
            free(del);
            registry->count--;
            nb_lock_release(&registry->lock);
            return NB_STATUS_SUCCESS;
        }
        pp = &(*pp)->next;
    }
    nb_lock_release(&registry->lock);
    return NB_STATUS_NOT_FOUND;
}

NB_DRIVER_REGISTRY_ENTRY *nb_driver_registry_find(NB_DRIVER_REGISTRY *registry,
                                                   const char *name) {
    if (!registry || !name) return NULL;
    nb_lock_acquire(&registry->lock);
    NB_DRIVER_REGISTRY_ENTRY *entry = registry->entries;
    while (entry) {
        if (nb_strncmp(entry->name, name, 64) == 0) {
            nb_lock_release(&registry->lock);
            return entry;
        }
        entry = entry->next;
    }
    nb_lock_release(&registry->lock);
    return NULL;
}

int nb_driver_registry_validate_dependencies(NB_DRIVER_REGISTRY *registry,
                                              NB_DRIVER_OBJECT *driver) {
    if (!registry || !driver) return 0;
    for (uint32_t i = 0; i < driver->dependency_count; i++) {
        NB_DRIVER_REGISTRY_ENTRY *dep = nb_driver_registry_find(registry,
                                                                 driver->dependencies[i]);
        if (!dep || !dep->loaded) return 0;
    }
    return 1;
}
