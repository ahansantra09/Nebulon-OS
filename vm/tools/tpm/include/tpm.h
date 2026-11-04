/*
 * tpm.h - Nebulon software virtual TPM tool surface.
 */

#ifndef NEB_TPM_TOOL_H
#define NEB_TPM_TOOL_H

#define TPM_TOOL_VERSION "1.0.0"

void tpm_usage(const char *prog);

int tpm_cmd_key_add(const char *name);
int tpm_cmd_key_list(void);
int tpm_cmd_key_remove(const char *name);
int tpm_cmd_verify(void);

#endif /* NEB_TPM_TOOL_H */
