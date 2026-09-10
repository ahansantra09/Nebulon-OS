#include "nbdrv.h"
#include "nbdrv_internal.h"
#include <stdlib.h>

NB_STATUS nb_power_set_state(NB_DEVICE_OBJECT *dev, NB_POWER_STATE state) {
    if (!dev) return NB_STATUS_INVALID_PARAMETER;
    dev->power_state = state;
    return NB_STATUS_SUCCESS;
}

NB_STATUS nb_power_get_state(NB_DEVICE_OBJECT *dev, NB_POWER_STATE *state) {
    if (!dev || !state) return NB_STATUS_INVALID_PARAMETER;
    *state = dev->power_state;
    return NB_STATUS_SUCCESS;
}
