/*
 * tpm_virtual.h - Nebulon virtual TPM tool surface.
 */

#ifndef TPM_VIRTUAL_H
#define TPM_VIRTUAL_H

#define TPM_VIRTUAL_TOOL_VERSION "1.0.0"

void tpm_virtual_usage(const char *prog);

int tpm_virtual_cmd_status(void);
int tpm_virtual_cmd_add_key(const char *name, const char *type_str,
                            const char *wrap_kwk /* nullable */);
int tpm_virtual_cmd_list_key(void);
int tpm_virtual_cmd_unwrap_key(const char *key_name,
                               const char *kwk_name);

#endif /* TPM_VIRTUAL_H */
