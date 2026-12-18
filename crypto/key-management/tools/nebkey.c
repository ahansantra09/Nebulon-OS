#include "pem.h"
#include "nbkm_keyfile.h"

#include <stdio.h>
#include <string.h>
#include <openssl/crypto.h>

struct signing_role {
    const char *name;
    const char *anchor;
};

static const struct signing_role roles[] = {
    {"stage2", "boot/crypto/verification/src/neb_verify.c:STAGE2_TRUSTED_PUBKEY"},
    {"nbm", "boot/nbm/security/src/neb_verify.c:TRUSTED_PUBKEY"},
    {"nbt", "boot/nbt/security/src/neb_verify.c:NBT_TRUSTED_PUBKEY"},
    {"ncfg", "boot/ncfg/security/src/neb_verify.c:NCFG_TRUSTED_PUBKEY"},
    {"nba", "boot/nba/security/src/neb_verify.c:NBA_TRUSTED_PUBKEY"},
    {"nbdrv", "boot/nebuloader/driver trust policy"},
    {"nkrn", "boot/nebuloader/kernel trust policy"}
};

static void usage(const char *program)
{
    fprintf(stderr,
        "Nebulon universal key manager\n"
        "Usage:\n"
        "  %s signing generate <role> <basename>\n"
        "  %s encryption nbkm-generate <output.nbkm>\n"
        "  %s help\n"
        "\nRoles: stage2, nbm, nbt, ncfg, nba, nbdrv, nkrn\n"
        "Signing roles remain cryptographically separate; generation code is shared.\n"
        "NBKM keys are generated per artifact, not per file format.\n",
        program, program, program);
}

static const char *role_anchor(const char *name)
{
    size_t i;
    for (i = 0; i < sizeof(roles) / sizeof(roles[0]); ++i)
        if (strcmp(name, roles[i].name) == 0)
            return roles[i].anchor;
    return NULL;
}

int main(int argc, char **argv)
{
    if (argc == 2 && (!strcmp(argv[1], "help") || !strcmp(argv[1], "--help"))) {
        usage(argv[0]);
        return 0;
    }
    if (argc == 5 && !strcmp(argv[1], "signing") &&
        !strcmp(argv[2], "generate")) {
        const char *anchor = role_anchor(argv[3]);
        if (!anchor) {
            fprintf(stderr, "nebkey: unknown signing role '%s'\n", argv[3]);
            usage(argv[0]);
            return 2;
        }
        return neb_pem_generate_keypair(argv[4], anchor) == 0 ? 0 : 1;
    }
    if (argc == 4 && !strcmp(argv[1], "encryption") &&
        !strcmp(argv[2], "nbkm-generate")) {
        uint8_t master_key[32];
        int rc = 1;
        if (neb_enc_keyfile_generate_random(master_key) == 0 &&
            neb_enc_keyfile_generate(argv[3], master_key) == 0) {
            puts("NBKM per-artifact key material generated (mode 0600).");
            rc = 0;
        }
        OPENSSL_cleanse(master_key, sizeof(master_key));
        return rc;
    }
    usage(argv[0]);
    return 2;
}
