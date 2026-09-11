#include "nbdrv.h"
#include "nbdrv_internal.h"
#include <stdlib.h>
#include <string.h>

NB_STATUS nb_stack_create(NB_DEVICE_STACK **out) {
    if (!out) return NB_STATUS_INVALID_PARAMETER;
    NB_DEVICE_STACK *stack = calloc(1, sizeof(NB_DEVICE_STACK));
    if (!stack) return NB_STATUS_INSUFFICIENT_RESOURCES;
    nb_lock_init(&stack->lock);
    *out = stack;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_stack_destroy(NB_DEVICE_STACK *stack) {
    if (!stack) return NB_STATUS_INVALID_PARAMETER;
    NB_DEVICE_STACK_ENTRY *entry = stack->top;
    while (entry) {
        NB_DEVICE_STACK_ENTRY *next = entry->next;
        free(entry);
        entry = next;
    }
    free(stack);
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_stack_attach(NB_DEVICE_STACK *stack, NB_DEVICE_OBJECT *device,
                          NB_STACK_POSITION position) {
    if (!stack || !device) return NB_STATUS_INVALID_PARAMETER;
    NB_DEVICE_STACK_ENTRY *entry = calloc(1, sizeof(NB_DEVICE_STACK_ENTRY));
    if (!entry) return NB_STATUS_INSUFFICIENT_RESOURCES;
    entry->device = device;
    entry->position = position;
    entry->dispatch = &device->dispatch;

    nb_lock_acquire(&stack->lock);
    if (!stack->top) {
        stack->top = entry;
        stack->bottom = entry;
        entry->next = NULL;
        entry->prev = NULL;
    } else if (position == NB_STACK_POSITION_UPPER_FILTER ||
               position == NB_STACK_POSITION_FDO) {
        entry->next = stack->top;
        entry->prev = NULL;
        if (stack->top) stack->top->prev = entry;
        stack->top = entry;
    } else {
        entry->next = NULL;
        entry->prev = stack->bottom;
        if (stack->bottom) stack->bottom->next = entry;
        stack->bottom = entry;
    }
    stack->depth++;
    nb_lock_release(&stack->lock);

    device->stack = stack;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_stack_detach(NB_DEVICE_STACK *stack, NB_DEVICE_OBJECT *device) {
    if (!stack || !device) return NB_STATUS_INVALID_PARAMETER;
    nb_lock_acquire(&stack->lock);
    NB_DEVICE_STACK_ENTRY *entry = stack->top;
    while (entry) {
        if (entry->device == device) {
            if (entry->prev) entry->prev->next = entry->next;
            else stack->top = entry->next;
            if (entry->next) entry->next->prev = entry->prev;
            else stack->bottom = entry->prev;
            stack->depth--;
            free(entry);
            nb_lock_release(&stack->lock);
            device->stack = NULL;
            return NB_STATUS_SUCCESS;
        }
        entry = entry->next;
    }
    nb_lock_release(&stack->lock);
    return NB_STATUS_NOT_FOUND;
}

NB_STATUS nb_stack_get_bottom(NB_DEVICE_STACK *stack, NB_DEVICE_OBJECT **out) {
    if (!stack || !out) return NB_STATUS_INVALID_PARAMETER;
    *out = stack->bottom ? stack->bottom->device : NULL;
    return *out ? NB_STATUS_SUCCESS : NB_STATUS_NOT_FOUND;
}

NB_STATUS nb_stack_get_top(NB_DEVICE_STACK *stack, NB_DEVICE_OBJECT **out) {
    if (!stack || !out) return NB_STATUS_INVALID_PARAMETER;
    *out = stack->top ? stack->top->device : NULL;
    return *out ? NB_STATUS_SUCCESS : NB_STATUS_NOT_FOUND;
}

static NB_DISPATCH_ROUTINE get_handler(NB_DISPATCH_TABLE *dt, NB_IRP_MJ major) {
    if (!dt) return NULL;
    switch (major) {
    case NB_IRP_MJ_CREATE:  return dt->create;
    case NB_IRP_MJ_CLOSE:   return dt->close;
    case NB_IRP_MJ_READ:    return dt->read;
    case NB_IRP_MJ_WRITE:   return dt->write;
    case NB_IRP_MJ_DEVICE_CONTROL: return dt->device_control;
    case NB_IRP_MJ_INTERNAL_DEVICE_CONTROL: return dt->internal_device_control;
    case NB_IRP_MJ_PNP:     return dt->pnp;
    case NB_IRP_MJ_POWER:   return dt->power;
    default: return NULL;
    }
}

NB_STATUS nb_stack_dispatch_down(NB_DEVICE_STACK *stack, NB_REQUEST *request,
                                 NB_STACK_POSITION start) {
    if (!stack || !request) return NB_STATUS_INVALID_PARAMETER;
    NB_STATUS status = NB_STATUS_SUCCESS;
    nb_lock_acquire(&stack->lock);
    NB_DEVICE_STACK_ENTRY *entry = stack->top;
    int started = (start == NB_STACK_POSITION_UPPER_FILTER ||
                   start == NB_STACK_POSITION_FDO) ? 0 : 1;
    while (entry) {
        if (!started) {
            if (entry->position == start ||
                entry->position == NB_STACK_POSITION_FDO ||
                entry->position == NB_STACK_POSITION_LOWER_FILTER ||
                entry->position == NB_STACK_POSITION_PDO) {
                started = 1;
            } else {
                entry = entry->next;
                continue;
            }
        }
        NB_DISPATCH_ROUTINE handler = get_handler(entry->dispatch, request->major_function);
        if (handler) {
            nb_lock_release(&stack->lock);
            status = handler(entry->device, request);
            nb_lock_acquire(&stack->lock);
            if (status != NB_STATUS_PENDING && status != NB_STATUS_SUCCESS)
                break;
        }
        entry = entry->next;
    }
    nb_lock_release(&stack->lock);
    return status;
}

NB_STATUS nb_stack_dispatch_up(NB_DEVICE_STACK *stack, NB_REQUEST *request,
                               NB_STACK_POSITION start) {
    if (!stack || !request) return NB_STATUS_INVALID_PARAMETER;
    NB_STATUS status = NB_STATUS_SUCCESS;
    nb_lock_acquire(&stack->lock);
    NB_DEVICE_STACK_ENTRY *entry = stack->bottom;
    int started = (start == NB_STACK_POSITION_PDO) ? 0 : 1;
    while (entry) {
        if (!started) {
            if (entry->position == start ||
                entry->position == NB_STACK_POSITION_FDO ||
                entry->position == NB_STACK_POSITION_UPPER_FILTER ||
                entry->position == NB_STACK_POSITION_PDO) {
                started = 1;
            } else {
                entry = entry->prev;
                continue;
            }
        }
        NB_DISPATCH_ROUTINE handler = get_handler(entry->dispatch, request->major_function);
        if (handler) {
            nb_lock_release(&stack->lock);
            status = handler(entry->device, request);
            nb_lock_acquire(&stack->lock);
            if (status != NB_STATUS_PENDING && status != NB_STATUS_SUCCESS)
                break;
        }
        entry = entry->prev;
    }
    nb_lock_release(&stack->lock);
    return status;
}
