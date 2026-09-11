#include "nbdrv.h"
#include "nbdrv_internal.h"
#include <stdlib.h>
#include <string.h>

void nb_ref_init(NB_REF_COUNT *ref) {
    if (!ref) return;
    ref->count = 1;
    nb_lock_init(&ref->lock);
}

void nb_ref_inc(NB_REF_COUNT *ref) {
    if (!ref) return;
    __sync_fetch_and_add(&ref->count, 1);
}

int nb_ref_dec(NB_REF_COUNT *ref) {
    if (!ref) return 0;
    return __sync_sub_and_fetch(&ref->count, 1);
}

int nb_ref_count(NB_REF_COUNT *ref) {
    if (!ref) return 0;
    return ref->count;
}

void nb_driver_ref_init(NB_REF_COUNT *ref) { nb_ref_init(ref); }
void nb_driver_ref_inc(NB_REF_COUNT *ref) { nb_ref_inc(ref); }
int  nb_driver_ref_dec(NB_REF_COUNT *ref) { return nb_ref_dec(ref); }
int  nb_driver_ref_count(NB_REF_COUNT *ref) { return nb_ref_count(ref); }

void nb_device_ref_inc(NB_DEVICE_OBJECT *dev) {
    if (dev) nb_ref_inc(&dev->ref_count);
}

int nb_device_ref_dec(NB_DEVICE_OBJECT *dev) {
    if (dev) return nb_ref_dec(&dev->ref_count);
    return 0;
}

int nb_device_ref_count(NB_DEVICE_OBJECT *dev) {
    if (dev) return nb_ref_count(&dev->ref_count);
    return 0;
}
