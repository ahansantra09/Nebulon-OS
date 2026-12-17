#ifndef NVTX_BUILTIN_H
#define NVTX_BUILTIN_H
#include "nvtx_service.h"
/* Register built-in providers/events after the caller has registered the
 * channels referenced by the catalog (Boot, Security, System). */
enum nvtx_service_status nvtx_service_register_builtin_catalog(NVTX_SERVICE *service, uint64_t principal);
const nvtx_event_manifest *nvtx_builtin_find_event(const char *event_code);
const nvtx_provider_manifest *nvtx_builtin_find_provider(const char *provider_guid);
const nvtx_provider_manifest *nvtx_builtin_find_provider(const char *provider_guid);
#endif
