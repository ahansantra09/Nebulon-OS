/*
 * nxfs_tool - Unified NXFS filesystem utility
 *
 * Combines: format, populate, copy, remove, ls, cat, mkdir, rename, check, bench
 *
 * Usage: nxfs_tool <command> [options] <device> [offset]
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "nxfs/nxfs.h"
#include "nxfs/dir.h"
#include "nxfs/file.h"
#include "nxfs/block.h"
#include "nxfs/volume.h"
#include "nxfs/format.h"
#include "nxfs/repair.h"
#include "nxfs/benchmark.h"
#include "../tools/file_backend.h"

/* ============================================================
 * Helpers
 * ============================================================ */

static nxfs_status_t open_volume(const char *device, uint64_t offset,
                                  nxfs_block_device_t *dev, nvl_volume_t *nvl,
                                  nxfs_volume_t *vol)
{
    nxfs_status_t st = nxfs_file_backend_open(dev, device, offset * 512, 512);
    if (st != NXFS_OK) return st;
    st = nvl_open(nvl, dev, 0);
    if (st != NXFS_OK) { nxfs_file_backend_close(dev); return st; }
    st = nxfs_mount(vol, nvl);
    if (st != NXFS_OK) { nvl_close(nvl); nxfs_file_backend_close(dev); return st; }
    return NXFS_OK;
}

static void close_volume(nxfs_volume_t *vol, nvl_volume_t *nvl,
                          nxfs_block_device_t *dev)
{
    nxfs_unmount(vol);
    nvl_close(nvl);
    nxfs_file_backend_close(dev);
}

static const char *strip_prefix(const char *path)
{
    if (!path) return path;
    if (path[0] >= 'A' && path[0] <= 'Z' && path[1] == ':') {
        const char *p = path + 2;
        if (*p == '\0') return "/";
        return p;
    }
    return path;
}

/* ============================================================
 * format - Format a partition as NXFS
 * ============================================================ */

static int cmd_format(int argc, char **argv)
{
    const char *device = NULL;
    const char *label = "N:";
    uint64_t offset = 0;
    uint64_t mft_size = 512;
    int force = 0;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-l") == 0 || strcmp(argv[i], "--label") == 0) {
            if (i + 1 < argc) label = argv[++i];
        } else if (strcmp(argv[i], "-m") == 0 || strcmp(argv[i], "--mft-size") == 0) {
            if (i + 1 < argc) mft_size = strtoull(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "-f") == 0 || strcmp(argv[i], "--force") == 0) {
            force = 1;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            fprintf(stderr, "Usage: %s format [options] <device> [offset]\n", argv[0]);
            fprintf(stderr, "\nOptions:\n");
            fprintf(stderr, "  -l, --label LABEL    Volume label (default: N:)\n");
            fprintf(stderr, "  -m, --mft-size NUM   MFT size in clusters (default: 512)\n");
            fprintf(stderr, "  -f, --force          Force format without confirmation\n");
            return 0;
        } else if (!device) {
            device = argv[i];
        } else {
            offset = strtoull(argv[i], NULL, 10);
        }
    }

    if (!device) {
        fprintf(stderr, "Error: No device specified\n");
        return 1;
    }

    if (!force) {
        fprintf(stderr, "WARNING: This will destroy all data on %s\n", device);
        fprintf(stderr, "Type 'yes' to confirm: ");
        char confirm[16];
        if (!fgets(confirm, sizeof(confirm), stdin) ||
            strncmp(confirm, "yes", 3) != 0) {
            fprintf(stderr, "Aborted.\n");
            return 1;
        }
    }

    fprintf(stderr, "Formatting %s as NXFS...\n", device);
    fprintf(stderr, "  Label: %s\n", label);
    fprintf(stderr, "  Offset: %lu sectors\n", (unsigned long)offset);
    fprintf(stderr, "  MFT size: %lu clusters\n", (unsigned long)mft_size);

    nxfs_block_device_t dev;
    nxfs_status_t st = nxfs_file_backend_open(&dev, device, offset * 512, 512);
    if (st != NXFS_OK) {
        fprintf(stderr, "Error: Cannot open device (%d)\n", st);
        return 1;
    }

    fprintf(stderr, "  Total sectors: %lu\n", (unsigned long)dev.total_sectors);

    /* Validate MFT size: at least 1 cluster, at most 10% of disk */
    uint64_t total_clusters = dev.total_sectors / (NXFS_CLUSTER_SIZE / 512);
    if (mft_size == 0) {
        fprintf(stderr, "Warning: MFT size 0 adjusted to 1 cluster\n");
        mft_size = 1;
    }
    if (mft_size > total_clusters / 10) {
        fprintf(stderr, "Warning: MFT size %lu capped to %lu clusters (10%% of disk)\n",
                (unsigned long)mft_size, (unsigned long)(total_clusters / 10));
        mft_size = total_clusters / 10;
        if (mft_size == 0) mft_size = 1;
    }

    nxfs_format_options_t opts;
    nxfs_format_default_options(&opts);
    strncpy(opts.label, label, sizeof(opts.label) - 1);
    opts.mft_size = mft_size;

    st = nxfs_format(&dev, 0, &opts);
    if (st != NXFS_OK) {
        fprintf(stderr, "Error: Format failed (%d)\n", st);
        nxfs_file_backend_close(&dev);
        return 1;
    }

    nxfs_file_backend_close(&dev);
    fprintf(stderr, "Format complete.\n");
    fprintf(stderr, "  Cluster size: %u bytes\n", opts.cluster_size);
    fprintf(stderr, "  Journal size: %lu clusters\n", (unsigned long)opts.journal_size);
    return 0;
}

/* ============================================================
 * populate - Create default directory tree
 * ============================================================ */

static int make_dir(nxfs_volume_t *vol, const char *path)
{
    nxfs_status_t st = nxfs_dir_create(vol, strip_prefix(path), 0);
    if (st == NXFS_OK) {
        fprintf(stderr, "  + %s/\n", path);
        return 0;
    } else if (st == NXFS_ERR_EXISTS) {
        return 0;
    }
    fprintf(stderr, "  ! %s: error %d\n", path, st);
    return 1;
}

static int copy_file_to_nxfs(nxfs_volume_t *vol, const char *src_path,
                              const char *nxfs_dest_path)
{
    FILE *fp = fopen(src_path, "rb");
    if (!fp) {
        fprintf(stderr, "  ! Cannot open source file: %s\n", src_path);
        return 1;
    }

    fseek(fp, 0, SEEK_END);
    long file_size = ftell(fp);
    fseek(fp, 0, SEEK_SET);

    nxfs_file_handle_t *handle = NULL;
    nxfs_status_t st = nxfs_file_open(vol, strip_prefix(nxfs_dest_path),
                                       NXFS_O_WRONLY | NXFS_O_CREATE | NXFS_O_TRUNCATE,
                                       &handle);

    if (st == NXFS_ERR_NOTFOUND || st == NXFS_ERR_NOTDIR) {
        /* Recursively create all parent directories */
        char tmp[1024];
        snprintf(tmp, sizeof(tmp), "%s", nxfs_dest_path);
        char *p = strrchr(tmp, '/');
        if (p) {
            *p = '\0';
            /* Walk up path creating each missing directory */
            char stack[1024];
            snprintf(stack, sizeof(stack), "%s", tmp);
            /* Collect dirs from root down to parent */
            char *dirs[64];
            int depth = 0;
            while (depth < 64 && stack[0] != '\0') {
                dirs[depth++] = strdup(stack);
                char *slash = strrchr(stack, '/');
                if (slash && slash != stack) {
                    *slash = '\0';
                } else if (slash == stack) {
                    /* Reached root, stop */
                    break;
                } else {
                    break;
                }
            }
            /* Create from root downward */
            for (int d = depth - 1; d >= 0; d--) {
                make_dir(vol, dirs[d]);
                free(dirs[d]);
            }
        }
        st = nxfs_file_open(vol, strip_prefix(nxfs_dest_path),
                             NXFS_O_WRONLY | NXFS_O_CREATE | NXFS_O_TRUNCATE,
                             &handle);
    }

    if (st != NXFS_OK) {
        fprintf(stderr, "  ! Cannot create NXFS file %s (error %d)\n", nxfs_dest_path, st);
        fclose(fp);
        return 1;
    }

    uint8_t buf[65536];
    long total_written = 0;

    while (!feof(fp)) {
        size_t nread = fread(buf, 1, sizeof(buf), fp);
        if (nread == 0) break;
        nxfs_ssize_t nwritten = nxfs_file_write(handle, buf, nread);
        if (nwritten < 0) {
            fprintf(stderr, "  ! Write error at offset %ld (error %ld)\n",
                    total_written, (long)nwritten);
            nxfs_file_close(handle);
            fclose(fp);
            return 1;
        }
        total_written += nwritten;
    }

    nxfs_file_close(handle);
    fclose(fp);
    fprintf(stderr, "  + %s -> %s (%ld bytes)\n", src_path, nxfs_dest_path, file_size);
    return 0;
}

static int populate_dirs(nxfs_volume_t *vol)
{
    int errors = 0;
    fprintf(stderr, "\nCreating directories...\n");

    errors += make_dir(vol, "Nebulon");
    errors += make_dir(vol, "Users");
    errors += make_dir(vol, "Program Files");
    errors += make_dir(vol, "Program Files (x86)");
    errors += make_dir(vol, "ProgramData");
    errors += make_dir(vol, "Temp");
    errors += make_dir(vol, "Windows");
    errors += make_dir(vol, "Recovery");
    errors += make_dir(vol, "Boot");
    errors += make_dir(vol, "EFI");
    errors += make_dir(vol, "pagefile.sys");
    errors += make_dir(vol, "hiberfil.sys");
    errors += make_dir(vol, "swapfile.sys");
    errors += make_dir(vol, "PerfLogs");

    errors += make_dir(vol, "Nebulon/System32");
    errors += make_dir(vol, "Nebulon/System32/drivers");
    errors += make_dir(vol, "Nebulon/System32/config");
    errors += make_dir(vol, "Nebulon/System32/catroot");
    errors += make_dir(vol, "Nebulon/System32/catroot2");
    errors += make_dir(vol, "Nebulon/System32/CodeIntegrity");
    errors += make_dir(vol, "Nebulon/System32/com");
    errors += make_dir(vol, "Nebulon/System32/comppkg");
    errors += make_dir(vol, "Nebulon/System32/Cryptography");
    errors += make_dir(vol, "Nebulon/System32/DriverStore");
    errors += make_dir(vol, "Nebulon/System32/DriverStore/FileRepository");
    errors += make_dir(vol, "Nebulon/System32/en-US");
    errors += make_dir(vol, "Nebulon/System32/fxs");
    errors += make_dir(vol, "Nebulon/System32/GroupPolicy");
    errors += make_dir(vol, "Nebulon/System32/ias");
    errors += make_dir(vol, "Nebulon/System32/IME");
    errors += make_dir(vol, "Nebulon/System32/imgutil");
    errors += make_dir(vol, "Nebulon/System32/inetsrv");
    errors += make_dir(vol, "Nebulon/System32/lang");
    errors += make_dir(vol, "Nebulon/System32/LogFiles");
    errors += make_dir(vol, "Nebulon/System32/Manifests");
    errors += make_dir(vol, "Nebulon/System32/Microsoft");
    errors += make_dir(vol, "Nebulon/System32/MsDtc");
    errors += make_dir(vol, "Nebulon/System32/oobe");
    errors += make_dir(vol, "Nebulon/System32/PerceptionSimulation");
    errors += make_dir(vol, "Nebulon/System32/spp");
    errors += make_dir(vol, "Nebulon/System32/sru");
    errors += make_dir(vol, "Nebulon/System32/TaskScheduler");
    errors += make_dir(vol, "Nebulon/System32/termmgr");
    errors += make_dir(vol, "Nebulon/System32/wbem");
    errors += make_dir(vol, "Nebulon/System32/wbem/Repository");
    errors += make_dir(vol, "Nebulon/System32/wcn");
    errors += make_dir(vol, "Nebulon/System32/wdi");
    errors += make_dir(vol, "Nebulon/System32/WinMetadata");
    errors += make_dir(vol, "Nebulon/System32/WindowsPowerShell");
    errors += make_dir(vol, "Nebulon/System32/WindowsPowerShell/v1.0");
    errors += make_dir(vol, "Nebulon/System32/wlidsvc");
    errors += make_dir(vol, "Nebulon/System32/wlpasvc");
    errors += make_dir(vol, "Nebulon/System32/wmi");
    errors += make_dir(vol, "Nebulon/System32/WaaS");
    errors += make_dir(vol, "Nebulon/System32/YUninstall");

    errors += make_dir(vol, "Nebulon/SysWOW64");
    errors += make_dir(vol, "Nebulon/SysWOW64/drivers");
    errors += make_dir(vol, "Nebulon/SysWOW64/config");
    errors += make_dir(vol, "Nebulon/SysWOW64/en-US");
    errors += make_dir(vol, "Nebulon/SysWOW64/wbem");
    errors += make_dir(vol, "Nebulon/SysWOW64/WindowsPowerShell");
    errors += make_dir(vol, "Nebulon/SysWOW64/WindowsPowerShell/v1.0");

    errors += make_dir(vol, "Nebulon/WinSxS");
    errors += make_dir(vol, "Nebulon/WinSxS/Backup");
    errors += make_dir(vol, "Nebulon/WinSxS/Manifests");
    errors += make_dir(vol, "Nebulon/WinSxS/Policies");
    errors += make_dir(vol, "Nebulon/WinSxS/ResetConfig");

    errors += make_dir(vol, "Nebulon/Boot");
    errors += make_dir(vol, "Nebulon/Boot/BAK");
    errors += make_dir(vol, "Nebulon/Boot/Fonts");
    errors += make_dir(vol, "Nebulon/Boot/Resources");

    errors += make_dir(vol, "Nebulon/Debug");
    errors += make_dir(vol, "Nebulon/Fonts");
    errors += make_dir(vol, "Nebulon/cursors");

    errors += make_dir(vol, "Nebulon/Globalization");
    errors += make_dir(vol, "Nebulon/Globalization/Sorting");
    errors += make_dir(vol, "Nebulon/Globalization/ELS");

    errors += make_dir(vol, "Nebulon/Help");
    errors += make_dir(vol, "Nebulon/Help/Windows");
    errors += make_dir(vol, "Nebulon/Help/Windows/Accessibility");

    errors += make_dir(vol, "Nebulon/INF");

    errors += make_dir(vol, "Nebulon/InputMethod");
    errors += make_dir(vol, "Nebulon/InputMethod/CHS");
    errors += make_dir(vol, "Nebulon/InputMethod/CHS/CHT");
    errors += make_dir(vol, "Nebulon/InputMethod/CHT");
    errors += make_dir(vol, "Nebulon/InputMethod/JPN");
    errors += make_dir(vol, "Nebulon/InputMethod/KOR");
    errors += make_dir(vol, "Nebulon/InputMethod/En");

    errors += make_dir(vol, "Nebulon/Logs");
    errors += make_dir(vol, "Nebulon/Logs/DISM");
    errors += make_dir(vol, "Nebulon/Logs/MoSetup");
    errors += make_dir(vol, "Nebulon/Logs/PBR");
    errors += make_dir(vol, "Nebulon/Logs/WindowsUpdate");

    errors += make_dir(vol, "Nebulon/Media");

    errors += make_dir(vol, "Nebulon/Microsoft.NET");
    errors += make_dir(vol, "Nebulon/Microsoft.NET/Framework");
    errors += make_dir(vol, "Nebulon/Microsoft.NET/Framework64");
    errors += make_dir(vol, "Nebulon/Microsoft.NET/Policy");
    errors += make_dir(vol, "Nebulon/Microsoft.NET/PolicyVersions");

    errors += make_dir(vol, "Nebulon/Minidump");
    errors += make_dir(vol, "Nebulon/OfflineTemplates");

    errors += make_dir(vol, "Nebulon/Panther");
    errors += make_dir(vol, "Nebulon/Panther/MigLog.xml.etl");

    errors += make_dir(vol, "Nebulon/PolicyDefinitions");
    errors += make_dir(vol, "Nebulon/PolicyDefinitions/en-US");
    errors += make_dir(vol, "Nebulon/PolicyDefinitions/ADMX");
    errors += make_dir(vol, "Nebulon/PolicyDefinitions/ADMX/en-US");

    errors += make_dir(vol, "Nebulon/PrintSupport");
    errors += make_dir(vol, "Nebulon/Provisioning");
    errors += make_dir(vol, "Nebulon/Registration");

    errors += make_dir(vol, "Nebulon/Resources");
    errors += make_dir(vol, "Nebulon/Resources/Alarms");
    errors += make_dir(vol, "Nebulon/Resources/Themes");
    errors += make_dir(vol, "Nebulon/Resources/WindowsActivationClient");
    errors += make_dir(vol, "Nebulon/Resources/WindowsEdgeBCHospitalityDisplay");

    errors += make_dir(vol, "Nebulon/ServiceProfiles");
    errors += make_dir(vol, "Nebulon/ServiceProfiles/LocalService");
    errors += make_dir(vol, "Nebulon/ServiceProfiles/LocalService/AppData");
    errors += make_dir(vol, "Nebulon/ServiceProfiles/LocalService/AppData/Local");
    errors += make_dir(vol, "Nebulon/ServiceProfiles/NetworkService");
    errors += make_dir(vol, "Nebulon/ServiceProfiles/NetworkService/AppData");
    errors += make_dir(vol, "Nebulon/ServiceProfiles/NetworkService/AppData/Local");

    errors += make_dir(vol, "Nebulon/Setup");
    errors += make_dir(vol, "Nebulon/Setup/Scripts");
    errors += make_dir(vol, "Nebulon/Setup/State");

    errors += make_dir(vol, "Nebulon/Shell");
    errors += make_dir(vol, "Nebulon/Shell/Components");
    errors += make_dir(vol, "Nebulon/Shell/Experiences");
    errors += make_dir(vol, "Nebulon/Shell/InputSwitch");

    errors += make_dir(vol, "Nebulon/Speech");
    errors += make_dir(vol, "Nebulon/Speech/OneCore");
    errors += make_dir(vol, "Nebulon/Speech/OneCore/Prompts");
    errors += make_dir(vol, "Nebulon/Speech/OneCorePBRPrompts");
    errors += make_dir(vol, "Nebulon/Speech/OneCorePBRPrompts/en-US");

    errors += make_dir(vol, "Nebulon/SystemResources");
    errors += make_dir(vol, "Nebulon/SystemResources/Defaults");
    errors += make_dir(vol, "Nebulon/SystemResources/Files");

    errors += make_dir(vol, "Nebulon/Tasks");
    errors += make_dir(vol, "Nebulon/Tracing");
    errors += make_dir(vol, "Nebulon/Troubleshooting");
    errors += make_dir(vol, "Nebulon/vss");

    errors += make_dir(vol, "Nebulon/Web");
    errors += make_dir(vol, "Nebulon/Web/System32");

    errors += make_dir(vol, "Nebulon/WindowsBootBSShellVRAMFiles");
    errors += make_dir(vol, "Nebulon/WindowsShieldingRuntimeFiles");
    errors += make_dir(vol, "Nebulon/WindowsUpdateTools");
    errors += make_dir(vol, "Nebulon/WoW64SystemService32");

    errors += make_dir(vol, "Nebulon/Installer");
    errors += make_dir(vol, "Nebulon/Installer/$PatchCache$");
    errors += make_dir(vol, "Nebulon/Installer/MSICACHE");

    errors += make_dir(vol, "Nebulon/LiveKernelReports");
    errors += make_dir(vol, "Nebulon/performance");
    errors += make_dir(vol, "Nebulon/schcache");

    errors += make_dir(vol, "Nebulon/security");
    errors += make_dir(vol, "Nebulon/security/auditing");
    errors += make_dir(vol, "Nebulon/security/auditdialogs");
    errors += make_dir(vol, "Nebulon/security/database");
    errors += make_dir(vol, "Nebulon/security/etwlog");
    errors += make_dir(vol, "Nebulon/security/templates");

    errors += make_dir(vol, "Nebulon/servicing");
    errors += make_dir(vol, "Nebulon/servicing/Packages");
    errors += make_dir(vol, "Nebulon/servicing/Stack");
    errors += make_dir(vol, "Nebulon/servicing/Stack/Session");

    errors += make_dir(vol, "Nebulon/AppCompat");
    errors += make_dir(vol, "Nebulon/AppCompat/Programs");
    errors += make_dir(vol, "Nebulon/AppCompat/Shared");

    errors += make_dir(vol, "Nebulon/appraiser");
    errors += make_dir(vol, "Nebulon/BestPractices");
    errors += make_dir(vol, "Nebulon/Camera");

    errors += make_dir(vol, "Nebulon/Diagnostics");
    errors += make_dir(vol, "Nebulon/Diagnostics/BasicDisplay");
    errors += make_dir(vol, "Nebulon/Diagnostics/BasicResolution");
    errors += make_dir(vol, "Nebulon/Diagnostics/BasicSafeMode");
    errors += make_dir(vol, "Nebulon/Diagnostics/NetSVCS");
    errors += make_dir(vol, "Nebulon/Diagnostics/optimized");
    errors += make_dir(vol, "Nebulon/Diagnostics/Scheduled");
    errors += make_dir(vol, "Nebulon/Diagnostics/SecondaryLogon");
    errors += make_dir(vol, "Nebulon/Diagnostics/timedate");

    errors += make_dir(vol, "Nebulon/DigitalLocker");
    errors += make_dir(vol, "Nebulon/Downloaded Program Files");

    errors += make_dir(vol, "Nebulon/Ecosystem");
    errors += make_dir(vol, "Nebulon/Ecosystem/EE");

    errors += make_dir(vol, "Nebulon/GameManufacturing");
    errors += make_dir(vol, "Nebulon/LiveCacheReports");
    errors += make_dir(vol, "Nebulon/OEMLogFiles");
    errors += make_dir(vol, "Nebulon/ProximityCommon");
    errors += make_dir(vol, "Nebulon/pushc");

    errors += make_dir(vol, "Users/Public");
    errors += make_dir(vol, "Users/Default");
    errors += make_dir(vol, "Users/Default/AppData");
    errors += make_dir(vol, "Users/Default/AppData/Local");
    errors += make_dir(vol, "Users/Default/AppData/Local/Microsoft");
    errors += make_dir(vol, "Users/Default/AppData/Local/Microsoft/Windows");
    errors += make_dir(vol, "Users/Default/AppData/Local/Microsoft/Windows/INetCache");
    errors += make_dir(vol, "Users/Default/AppData/Local/Microsoft/Windows/INetCookies");
    errors += make_dir(vol, "Users/Default/AppData/Local/Microsoft/Windows/NetRoamPreference.dat");
    errors += make_dir(vol, "Users/Default/AppData/Local/Microsoft/Windows/Shell");
    errors += make_dir(vol, "Users/Default/AppData/Local/Microsoft/Windows/Temporary Internet Files");
    errors += make_dir(vol, "Users/Default/AppData/Local/Microsoft/Windows/WinX");
    errors += make_dir(vol, "Users/Default/AppData/Local/Packages");
    errors += make_dir(vol, "Users/Default/AppData/Local/Temp");
    errors += make_dir(vol, "Users/Default/AppData/Roaming");
    errors += make_dir(vol, "Users/Default/AppData/Roaming/Microsoft");
    errors += make_dir(vol, "Users/Default/AppData/Roaming/Microsoft/Windows");
    errors += make_dir(vol, "Users/Default/AppData/Roaming/Microsoft/Windows/Network Shortcuts");
    errors += make_dir(vol, "Users/Default/AppData/Roaming/Microsoft/Windows/Printer Shortcuts");
    errors += make_dir(vol, "Users/Default/AppData/Roaming/Microsoft/Windows/Recent");
    errors += make_dir(vol, "Users/Default/AppData/Roaming/Microsoft/Windows/SendTo");
    errors += make_dir(vol, "Users/Default/AppData/Roaming/Microsoft/Windows/Start Menu");
    errors += make_dir(vol, "Users/Default/AppData/Roaming/Microsoft/Windows/Start Menu/Programs");
    errors += make_dir(vol, "Users/Default/AppData/Roaming/Microsoft/Windows/Start Menu/Programs/Startup");
    errors += make_dir(vol, "Users/Default/AppData/Roaming/Microsoft/Windows/Templates");
    errors += make_dir(vol, "Users/Default/Desktop");
    errors += make_dir(vol, "Users/Default/Documents");
    errors += make_dir(vol, "Users/Default/Downloads");
    errors += make_dir(vol, "Users/Default/Favorites");
    errors += make_dir(vol, "Users/Default/Links");
    errors += make_dir(vol, "Users/Default/Music");
    errors += make_dir(vol, "Users/Default/Pictures");
    errors += make_dir(vol, "Users/Default/Saved Games");
    errors += make_dir(vol, "Users/Default/Videos");

    errors += make_dir(vol, "Users/Public/AccountPictures");
    errors += make_dir(vol, "Users/Public/Desktop");
    errors += make_dir(vol, "Users/Public/Documents");
    errors += make_dir(vol, "Users/Public/Downloads");
    errors += make_dir(vol, "Users/Public/Favorites");
    errors += make_dir(vol, "Users/Public/Libraries");
    errors += make_dir(vol, "Users/Public/Music");
    errors += make_dir(vol, "Users/Public/Pictures");
    errors += make_dir(vol, "Users/Public/Recorded TV");
    errors += make_dir(vol, "Users/Public/Videos");

    errors += make_dir(vol, "Program Files/Common Files");
    errors += make_dir(vol, "Program Files/Common Files/Microsoft Shared");
    errors += make_dir(vol, "Program Files/Common Files/Microsoft Shared/ClickToRun");
    errors += make_dir(vol, "Program Files/Common Files/Microsoft Shared/Ink");
    errors += make_dir(vol, "Program Files/Common Files/Microsoft Shared/MSInfo");
    errors += make_dir(vol, "Program Files/Common Files/Microsoft Shared/OfficeSoftwareProtectionPlatform");
    errors += make_dir(vol, "Program Files/Common Files/Microsoft Shared/Source Engine");
    errors += make_dir(vol, "Program Files/Common Files/Microsoft Shared/TextEncoding");
    errors += make_dir(vol, "Program Files/Common Files/Microsoft Shared/VC");
    errors += make_dir(vol, "Program Files/Common Files/Microsoft Shared/ink");
    errors += make_dir(vol, "Program Files/Common Files/Microsoft Shared/msinfo");
    errors += make_dir(vol, "Program Files/Common Files/OEM");
    errors += make_dir(vol, "Program Files/Common Files/System");
    errors += make_dir(vol, "Program Files/Common Files/System/en-US");
    errors += make_dir(vol, "Program Files/Common Files/system/msmq");
    errors += make_dir(vol, "Program Files/Common Files/system/ole db");
    errors += make_dir(vol, "Program Files/Common Files/System/MSMAPI");
    errors += make_dir(vol, "Program Files/Common Files/System/MSMAPI/1033");
    errors += make_dir(vol, "Program Files/Common Files/System/wab");
    errors += make_dir(vol, "Program Files/Common Files/System/wab/EN-US");
    errors += make_dir(vol, "Program Files/Internet Explorer");
    errors += make_dir(vol, "Program Files/Internet Explorer/EN-US");
    errors += make_dir(vol, "Program Files/Internet Explorer/Signatures");
    errors += make_dir(vol, "Program Files/Internet Explorer/Tours");
    errors += make_dir(vol, "Program Files/Internet Explorer/images");
    errors += make_dir(vol, "Program Files/Windows Defender");
    errors += make_dir(vol, "Program Files/Windows Defender/Platform");
    errors += make_dir(vol, "Program Files/Windows Defender/Signatures");
    errors += make_dir(vol, "Program Files/Windows Mail");
    errors += make_dir(vol, "Program Files/Windows Mail/WinMail");
    errors += make_dir(vol, "Program Files/Windows Media Player");
    errors += make_dir(vol, "Program Files/Windows Media Player/Network Sharing");
    errors += make_dir(vol, "Program Files/Windows NT");
    errors += make_dir(vol, "Program Files/Windows NT/Accessories");
    errors += make_dir(vol, "Program Files/Windows NT/Accessories/wordpadfilter.dll");
    errors += make_dir(vol, "Program Files/Windows NT/Table Text Service");
    errors += make_dir(vol, "Program Files/Windows Photo Viewer");
    errors += make_dir(vol, "Program Files/Windows Photo Viewer/en-US");
    errors += make_dir(vol, "Program Files/Windows Portable Devices");
    errors += make_dir(vol, "Program Files/Windows Sidebar");

    errors += make_dir(vol, "Program Files (x86)/Common Files");
    errors += make_dir(vol, "Program Files (x86)/Common Files/Microsoft Shared");
    errors += make_dir(vol, "Program Files (x86)/Common Files/Microsoft Shared/ClickToRun");
    errors += make_dir(vol, "Program Files (x86)/Common Files/Microsoft Shared/Ink");
    errors += make_dir(vol, "Program Files (x86)/Common Files/Services");
    errors += make_dir(vol, "Program Files (x86)/Common Files/System");
    errors += make_dir(vol, "Program Files (x86)/Common Files/system/msmq");
    errors += make_dir(vol, "Program Files (x86)/Common Files/system/ole db");
    errors += make_dir(vol, "Program Files (x86)/Common Files/system/wab");
    errors += make_dir(vol, "Program Files (x86)/Internet Explorer");
    errors += make_dir(vol, "Program Files (x86)/Internet Explorer/Connection Wizard");
    errors += make_dir(vol, "Program Files (x86)/Internet Explorer/EN-US");
    errors += make_dir(vol, "Program Files (x86)/Internet Explorer/Signatures");
    errors += make_dir(vol, "Program Files (x86)/Internet Explorer/images");
    errors += make_dir(vol, "Program Files (x86)/Windows Defender");
    errors += make_dir(vol, "Program Files (x86)/Windows Mail");
    errors += make_dir(vol, "Program Files (x86)/Windows Media Player");
    errors += make_dir(vol, "Program Files (x86)/Windows NT");
    errors += make_dir(vol, "Program Files (x86)/Windows NT/Accessories");
    errors += make_dir(vol, "Program Files (x86)/Windows NT/Table Text Service");
    errors += make_dir(vol, "Program Files (x86)/Windows Photo Viewer");
    errors += make_dir(vol, "Program Files (x86)/Windows Portable Devices");
    errors += make_dir(vol, "Program Files (x86)/Windows Sidebar");

    errors += make_dir(vol, "ProgramData/Microsoft");
    errors += make_dir(vol, "ProgramData/Microsoft/Windows");
    errors += make_dir(vol, "ProgramData/Microsoft/Windows/Start Menu");
    errors += make_dir(vol, "ProgramData/Microsoft/Windows/Start Menu/Programs");
    errors += make_dir(vol, "ProgramData/Microsoft/Windows/Start Menu/Programs/Startup");
    errors += make_dir(vol, "ProgramData/Microsoft/Windows/Start Menu/Programs/Administrative Tools");
    errors += make_dir(vol, "ProgramData/Microsoft/Windows/Start Menu/Programs/Accessories");
    errors += make_dir(vol, "ProgramData/Microsoft/Windows/Start Menu/Programs/Accessibility");
    errors += make_dir(vol, "ProgramData/Microsoft/Windows/Start Menu/Programs/Maintenance");
    errors += make_dir(vol, "ProgramData/Microsoft/Windows/Templates");
    errors += make_dir(vol, "ProgramData/Microsoft/Windows/WER");
    errors += make_dir(vol, "ProgramData/Microsoft/Windows/WER/ReportArchive");
    errors += make_dir(vol, "ProgramData/Microsoft/Windows/WER/ReportQueue");
    errors += make_dir(vol, "ProgramData/Microsoft/Windows/WER/SysWOW64");
    errors += make_dir(vol, "ProgramData/Microsoft/Windows/WER/temp");
    errors += make_dir(vol, "ProgramData/Microsoft/Crypto");
    errors += make_dir(vol, "ProgramData/Microsoft/Crypto/Keys");
    errors += make_dir(vol, "ProgramData/Microsoft/Crypto/PCUSample");
    errors += make_dir(vol, "ProgramData/Microsoft/Crypto/SystemKeys");
    errors += make_dir(vol, "ProgramData/Microsoft/DeviceSync");
    errors += make_dir(vol, "ProgramData/Microsoft/DRM");
    errors += make_dir(vol, "ProgramData/Microsoft/DRM/Server");
    errors += make_dir(vol, "ProgramData/Microsoft/EdgeUpdate");
    errors += make_dir(vol, "ProgramData/Microsoft/EdgeUpdate/Log");
    errors += make_dir(vol, "ProgramData/Microsoft/IdentityCRL");
    errors += make_dir(vol, "ProgramData/Microsoft/IdentityCRL/production");
    errors += make_dir(vol, "ProgramData/Microsoft/IdentityCRL/production/Temp");
    errors += make_dir(vol, "ProgramData/Microsoft/MapDataStore");
    errors += make_dir(vol, "ProgramData/Microsoft/Network");
    errors += make_dir(vol, "ProgramData/Microsoft/Network/Connections");
    errors += make_dir(vol, "ProgramData/Microsoft/Network/Downloader");
    errors += make_dir(vol, "ProgramData/Microsoft/Network/dsstore");
    errors += make_dir(vol, "ProgramData/Microsoft/RAC");
    errors += make_dir(vol, "ProgramData/Microsoft/RAC/StateData");
    errors += make_dir(vol, "ProgramData/Microsoft/RAC/StateData/Pub");
    errors += make_dir(vol, "ProgramData/Microsoft/RAC/Temp");
    errors += make_dir(vol, "ProgramData/Microsoft/RAC/StructuredLogging");
    errors += make_dir(vol, "ProgramData/Microsoft/RAC/StructuredLogging/ErrorDetails");
    errors += make_dir(vol, "ProgramData/Microsoft/RAC/StructuredLogging/SdbLogging");
    errors += make_dir(vol, "ProgramData/Microsoft/RAC/StructuredLogging/Upload");
    errors += make_dir(vol, "ProgramData/Microsoft/RAC/UnstructuredLogging");
    errors += make_dir(vol, "ProgramData/Microsoft/RAC/UnstructuredLogging/ErrorDetails");
    errors += make_dir(vol, "ProgramData/Microsoft/RAC/UnstructuredLogging/SdbLogging");
    errors += make_dir(vol, "ProgramData/Microsoft/RAC/UnstructuredLogging/Upload");
    errors += make_dir(vol, "ProgramData/Microsoft/RAC/WTS");
    errors += make_dir(vol, "ProgramData/Microsoft/RAC/WTS/Temp");
    errors += make_dir(vol, "ProgramData/Microsoft/Search");
    errors += make_dir(vol, "ProgramData/Microsoft/Search/Data");
    errors += make_dir(vol, "ProgramData/Microsoft/Search/Data/Applications");
    errors += make_dir(vol, "ProgramData/Microsoft/Search/Data/Temp");
    errors += make_dir(vol, "ProgramData/Microsoft/Spectrum");
    errors += make_dir(vol, "ProgramData/Microsoft/Spectrum/PersistedSpatialVerdicts");
    errors += make_dir(vol, "ProgramData/Microsoft/Windows/Start Menu/Programs/Administrative Tools");
    errors += make_dir(vol, "ProgramData/Microsoft/Windows/Start Menu/Programs/Startup");
    errors += make_dir(vol, "ProgramData/Microsoft/WindowsApps");
    errors += make_dir(vol, "ProgramData/Packages");
    errors += make_dir(vol, "ProgramData/Oracle");
    errors += make_dir(vol, "ProgramData/Oracle/Java");
    errors += make_dir(vol, "ProgramData/Oracle/Java/InstallCache");
    errors += make_dir(vol, "ProgramData/regid.1991-06.com.microsoft");
    errors += make_dir(vol, "ProgramData/USOPrivate");
    errors += make_dir(vol, "ProgramData/USOPrivate/UpdateStore");
    errors += make_dir(vol, "ProgramData/USOShared");
    errors += make_dir(vol, "ProgramData/USOShared/Logs");

    errors += make_dir(vol, "Temp/WindowsUpdate");
    errors += make_dir(vol, "Temp/Printers");
    errors += make_dir(vol, "Temp/Sessions");
    errors += make_dir(vol, "Temp/SDIAG");
    errors += make_dir(vol, "Temp/MRT");

    errors += make_dir(vol, "Recovery/Winre");

    errors += make_dir(vol, "Boot/BCD");
    errors += make_dir(vol, "Boot/Fonts");
    errors += make_dir(vol, "Boot/Resources");

    errors += make_dir(vol, "EFI");
    errors += make_dir(vol, "EFI/Microsoft");
    errors += make_dir(vol, "EFI/Microsoft/Boot");
    errors += make_dir(vol, "EFI/Microsoft/Boot/Fonts");
    errors += make_dir(vol, "EFI/Microsoft/Boot/zh-Hans");
    errors += make_dir(vol, "EFI/Microsoft/Boot/zh-Hant");
    errors += make_dir(vol, "EFI/Microsoft/Boot/ja-JP");
    errors += make_dir(vol, "EFI/Microsoft/Boot/ko-KR");

    errors += make_dir(vol, "PerfLogs/Admin");
    errors += make_dir(vol, "PerfLogs/System");

    return errors;
}

static int cmd_populate(int argc, char **argv)
{
    const char *device = NULL;
    uint64_t offset = 0;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            fprintf(stderr, "Usage: %s populate <device> [offset]\n", argv[0]);
            return 0;
        } else if (!device) {
            device = argv[i];
        } else {
            offset = strtoull(argv[i], NULL, 10);
        }
    }

    if (!device) {
        fprintf(stderr, "Error: No device specified\n");
        return 1;
    }

    fprintf(stderr, "NXFS Populate: %s\n", device);
    fprintf(stderr, "  Offset: %lu sectors\n", (unsigned long)offset);

    nxfs_block_device_t dev;
    nvl_volume_t nvl;
    nxfs_volume_t vol;
    nxfs_status_t st = open_volume(device, offset, &dev, &nvl, &vol);
    if (st != NXFS_OK) {
        fprintf(stderr, "Error: Cannot mount volume (%d)\n", st);
        return 1;
    }

    int errors = populate_dirs(&vol);
    fprintf(stderr, "\nDone. %d errors.\n", errors);

    /* Quick verification before close */
    fprintf(stderr, "\nVerifying...\n");
    const char *verify_dirs[] = {"/", "/Boot", "/EFI", "/Nebulon", "/Users", "/Program Files", "/PerfLogs", NULL};
    for (int i = 0; verify_dirs[i]; i++) {
        nxfs_dir_handle_t *dh = NULL;
        st = nxfs_dir_open(&vol, verify_dirs[i], &dh);
        if (st != NXFS_OK) { fprintf(stderr, "  FAIL: %s open error %d\n", verify_dirs[i], st); continue; }
        int cnt = 0;
        nxfs_dirent_t entry;
        while (nxfs_dir_read(dh, &entry) == NXFS_OK) cnt++;
        nxfs_dir_close(dh);
        fprintf(stderr, "  %s: %d entries\n", verify_dirs[i], cnt);
    }

    close_volume(&vol, &nvl, &dev);
    return errors > 0 ? 1 : 0;
}

/* ============================================================
 * copy-in - Copy local file into NXFS
 * ============================================================ */

static int cmd_copy_in(int argc, char **argv)
{
    const char *device = NULL;
    const char *src_path = NULL;
    const char *nxfs_dest = NULL;
    uint64_t offset = 0;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            fprintf(stderr, "Usage: %s copy-in <device> <src_path> <nxfs_dest> [offset]\n", argv[0]);
            return 0;
        } else if (!device) {
            device = argv[i];
        } else if (!src_path) {
            src_path = argv[i];
        } else if (!nxfs_dest) {
            nxfs_dest = argv[i];
        } else {
            offset = strtoull(argv[i], NULL, 10);
        }
    }

    if (!device || !src_path || !nxfs_dest) {
        fprintf(stderr, "Error: copy-in requires <device> <src_path> <nxfs_dest>\n");
        return 1;
    }

    fprintf(stderr, "NXFS Copy-In: %s -> %s\n", src_path, nxfs_dest);

    nxfs_block_device_t dev;
    nvl_volume_t nvl;
    nxfs_volume_t vol;
    nxfs_status_t st = open_volume(device, offset, &dev, &nvl, &vol);
    if (st != NXFS_OK) {
        fprintf(stderr, "Error: Cannot mount volume (%d)\n", st);
        return 1;
    }

    int errors = copy_file_to_nxfs(&vol, src_path, nxfs_dest);
    fprintf(stderr, "\nDone. %d errors.\n", errors);

    close_volume(&vol, &nvl, &dev);
    return errors > 0 ? 1 : 0;
}

/* ============================================================
 * copy-out - Copy file from NXFS to local
 * ============================================================ */

static int cmd_copy_out(int argc, char **argv)
{
    const char *device = NULL;
    const char *nxfs_src = NULL;
    const char *local_dest = NULL;
    uint64_t offset = 0;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            fprintf(stderr, "Usage: %s copy-out <device> <nxfs_src> <local_dest> [offset]\n", argv[0]);
            return 0;
        } else if (!device) {
            device = argv[i];
        } else if (!nxfs_src) {
            nxfs_src = argv[i];
        } else if (!local_dest) {
            local_dest = argv[i];
        } else {
            offset = strtoull(argv[i], NULL, 10);
        }
    }

    if (!device || !nxfs_src || !local_dest) {
        fprintf(stderr, "Error: copy-out requires <device> <nxfs_src> <local_dest>\n");
        return 1;
    }

    fprintf(stderr, "NXFS Copy-Out: %s -> %s\n", nxfs_src, local_dest);

    nxfs_block_device_t dev;
    nvl_volume_t nvl;
    nxfs_volume_t vol;
    nxfs_status_t st = open_volume(device, offset, &dev, &nvl, &vol);
    if (st != NXFS_OK) {
        fprintf(stderr, "Error: Cannot mount volume (%d)\n", st);
        return 1;
    }

    nxfs_file_handle_t *fh = NULL;
    st = nxfs_file_open(&vol, strip_prefix(nxfs_src), NXFS_O_RDONLY, &fh);
    if (st != NXFS_OK) {
        fprintf(stderr, "Error: Cannot open '%s' (%d)\n", nxfs_src, st);
        close_volume(&vol, &nvl, &dev);
        return 1;
    }

    FILE *fp = fopen(local_dest, "wb");
    if (!fp) {
        fprintf(stderr, "Error: Cannot create '%s'\n", local_dest);
        nxfs_file_close(fh);
        close_volume(&vol, &nvl, &dev);
        return 1;
    }

    uint8_t buf[65536];
    long total = 0;
    for (;;) {
        nxfs_ssize_t n = nxfs_file_read(fh, buf, sizeof(buf));
        if (n <= 0) break;
        fwrite(buf, 1, (size_t)n, fp);
        total += n;
    }

    nxfs_file_close(fh);
    fclose(fp);
    fprintf(stderr, "  + %s -> %s (%ld bytes)\n", nxfs_src, local_dest, total);

    close_volume(&vol, &nvl, &dev);
    return 0;
}

/* ============================================================
 * rm - Remove files/directories
 * ============================================================ */

static int cmd_rm(int argc, char **argv)
{
    const char *device = NULL;
    uint64_t offset = 0;
    int force = 0;
    const char *paths[64];
    int path_count = 0;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-f") == 0 || strcmp(argv[i], "--force") == 0) {
            force = 1;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            fprintf(stderr, "Usage: %s rm [-f] <device> [offset] <path> ...\n", argv[0]);
            return 0;
        } else if (!device) {
            device = argv[i];
        } else if (offset == 0 && path_count == 0) {
            int is_number = 1;
            for (const char *p = argv[i]; *p; p++) {
                if (*p < '0' || *p > '9') { is_number = 0; break; }
            }
            if (is_number && strlen(argv[i]) > 0) {
                offset = strtoull(argv[i], NULL, 10);
            } else {
                paths[path_count++] = argv[i];
            }
        } else {
            if (path_count >= 64) {
                fprintf(stderr, "Error: Too many paths (max 64)\n");
                return 1;
            }
            paths[path_count++] = argv[i];
        }
    }

    if (!device || path_count == 0) {
        fprintf(stderr, "Error: rm requires <device> <path> ...\n");
        return 1;
    }

    nxfs_block_device_t dev;
    nvl_volume_t nvl;
    nxfs_volume_t vol;
    nxfs_status_t st = open_volume(device, offset, &dev, &nvl, &vol);
    if (st != NXFS_OK) {
        fprintf(stderr, "Error: Cannot mount volume (%d)\n", st);
        return 1;
    }

    int errors = 0;
    for (int i = 0; i < path_count; i++) {
        if (!force) {
            fprintf(stderr, "Remove '%s'? [y/N] ", paths[i]);
            char confirm[16];
            if (!fgets(confirm, sizeof(confirm), stdin) ||
                (confirm[0] != 'y' && confirm[0] != 'Y')) {
                fprintf(stderr, "Skipped.\n");
                continue;
            }
        }

        const char *stripped = strip_prefix(paths[i]);
        st = nxfs_file_delete(&vol, stripped);
        if (st != NXFS_OK) {
            st = nxfs_dir_delete(&vol, stripped);
        }

        if (st != NXFS_OK) {
            if (force) {
                /* With -f, silently ignore missing files */
            } else {
                fprintf(stderr, "Error: Cannot remove '%s' (%d)\n", paths[i], st);
                errors++;
            }
        } else {
            fprintf(stderr, "Removed '%s'\n", paths[i]);
        }
    }

    close_volume(&vol, &nvl, &dev);
    return errors > 0 ? 1 : 0;
}

/* ============================================================
 * ls - List directory contents
 * ============================================================ */

static int cmd_ls(int argc, char **argv)
{
    const char *device = NULL;
    const char *path = "/";
    uint64_t offset = 0;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            fprintf(stderr, "Usage: %s ls <device> [offset] [path]\n", argv[0]);
            return 0;
        } else if (!device) {
            device = argv[i];
        } else if (offset == 0 && path[0] == '/') {
            int is_number = 1;
            for (const char *p = argv[i]; *p; p++) {
                if (*p < '0' || *p > '9') { is_number = 0; break; }
            }
            if (is_number && strlen(argv[i]) > 0) {
                offset = strtoull(argv[i], NULL, 10);
            } else {
                path = argv[i];
            }
        } else {
            path = argv[i];
        }
    }

    if (!device) {
        fprintf(stderr, "Error: No device specified\n");
        return 1;
    }

    nxfs_block_device_t dev;
    nvl_volume_t nvl;
    nxfs_volume_t vol;
    nxfs_status_t st = open_volume(device, offset, &dev, &nvl, &vol);
    if (st != NXFS_OK) {
        fprintf(stderr, "Error: Cannot mount volume (%d)\n", st);
        return 1;
    }

    nxfs_dir_handle_t *dh = NULL;
    st = nxfs_dir_open(&vol, strip_prefix(path), &dh);
    if (st != NXFS_OK) {
        fprintf(stderr, "Error: Cannot open directory '%s' (%d)\n", path, st);
        close_volume(&vol, &nvl, &dev);
        return 1;
    }

    fprintf(stderr, "Directory listing: %s\n\n", path);

    nxfs_dirent_t entry;
    int count = 0;
    while (nxfs_dir_read(dh, &entry) == NXFS_OK) {
        const char *type_str = (entry.type == NXFS_FILE_DIR) ? "<DIR>" : "     ";
        fprintf(stderr, "%s  %10lu  %s\n", type_str, (unsigned long)entry.size, entry.name);
        count++;
    }

    fprintf(stderr, "\n%d item(s)\n", count);

    nxfs_dir_close(dh);
    close_volume(&vol, &nvl, &dev);
    return 0;
}

/* ============================================================
 * cat - Print file contents to stdout
 * ============================================================ */

static int cmd_cat(int argc, char **argv)
{
    const char *device = NULL;
    const char *path = NULL;
    uint64_t offset = 0;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            fprintf(stderr, "Usage: %s cat <device> [offset] <path>\n", argv[0]);
            return 0;
        } else if (!device) {
            device = argv[i];
        } else if (offset == 0 && !path) {
            int is_number = 1;
            for (const char *p = argv[i]; *p; p++) {
                if (*p < '0' || *p > '9') { is_number = 0; break; }
            }
            if (is_number && strlen(argv[i]) > 0) {
                offset = strtoull(argv[i], NULL, 10);
            } else {
                path = argv[i];
            }
        } else {
            path = argv[i];
        }
    }

    if (!device || !path) {
        fprintf(stderr, "Error: cat requires <device> <path>\n");
        return 1;
    }

    nxfs_block_device_t dev;
    nvl_volume_t nvl;
    nxfs_volume_t vol;
    nxfs_status_t st = open_volume(device, offset, &dev, &nvl, &vol);
    if (st != NXFS_OK) {
        fprintf(stderr, "Error: Cannot mount volume (%d)\n", st);
        return 1;
    }

    nxfs_file_handle_t *fh = NULL;
    st = nxfs_file_open(&vol, strip_prefix(path), NXFS_O_RDONLY, &fh);
    if (st != NXFS_OK) {
        fprintf(stderr, "Error: Cannot open '%s' (%d)\n", path, st);
        close_volume(&vol, &nvl, &dev);
        return 1;
    }

    /* Check if opened path is a directory via MFT flags */
    {
        uint8_t rec_buf[NXFS_MFT_RECORD_SIZE];
        mft_record_header_t *rec = (mft_record_header_t *)rec_buf;
        if (nxfs_read_mft_record(&vol, fh->inode, rec) == NXFS_OK &&
            (rec->flags & MFT_FLAG_DIRECTORY)) {
            nxfs_file_close(fh);
            fprintf(stderr, "Error: '%s' is a directory\n", path);
            close_volume(&vol, &nvl, &dev);
            return 1;
        }
    }

    uint8_t buf[65536];
    for (;;) {
        nxfs_ssize_t n = nxfs_file_read(fh, buf, sizeof(buf));
        if (n <= 0) break;
        fwrite(buf, 1, (size_t)n, stdout);
    }

    nxfs_file_close(fh);
    close_volume(&vol, &nvl, &dev);
    return 0;
}

/* ============================================================
 * mkdir - Create directory
 * ============================================================ */

static int cmd_mkdir(int argc, char **argv)
{
    const char *device = NULL;
    const char *path = NULL;
    uint64_t offset = 0;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            fprintf(stderr, "Usage: %s mkdir <device> [offset] <path>\n", argv[0]);
            return 0;
        } else if (!device) {
            device = argv[i];
        } else if (offset == 0 && !path) {
            int is_number = 1;
            for (const char *p = argv[i]; *p; p++) {
                if (*p < '0' || *p > '9') { is_number = 0; break; }
            }
            if (is_number && strlen(argv[i]) > 0) {
                offset = strtoull(argv[i], NULL, 10);
            } else {
                path = argv[i];
            }
        } else {
            path = argv[i];
        }
    }

    if (!device || !path) {
        fprintf(stderr, "Error: mkdir requires <device> <path>\n");
        return 1;
    }

    nxfs_block_device_t dev;
    nvl_volume_t nvl;
    nxfs_volume_t vol;
    nxfs_status_t st = open_volume(device, offset, &dev, &nvl, &vol);
    if (st != NXFS_OK) {
        fprintf(stderr, "Error: Cannot mount volume (%d)\n", st);
        return 1;
    }

    st = nxfs_dir_create(&vol, strip_prefix(path), 0);
    if (st == NXFS_OK) {
        fprintf(stderr, "Created directory '%s'\n", path);
    } else if (st == NXFS_ERR_EXISTS) {
        fprintf(stderr, "Directory '%s' already exists\n", path);
    } else {
        fprintf(stderr, "Error: Cannot create '%s' (%d)\n", path, st);
    }

    close_volume(&vol, &nvl, &dev);
    return (st != NXFS_OK && st != NXFS_ERR_EXISTS) ? 1 : 0;
}

/* ============================================================
 * rename - Rename file or directory
 * ============================================================ */

static int cmd_rename(int argc, char **argv)
{
    const char *device = NULL;
    const char *old_path = NULL;
    const char *new_path = NULL;
    uint64_t offset = 0;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            fprintf(stderr, "Usage: %s rename <device> [offset] <old_path> <new_path>\n", argv[0]);
            return 0;
        } else if (!device) {
            device = argv[i];
        } else if (offset == 0 && !old_path) {
            int is_number = 1;
            for (const char *p = argv[i]; *p; p++) {
                if (*p < '0' || *p > '9') { is_number = 0; break; }
            }
            if (is_number && strlen(argv[i]) > 0) {
                offset = strtoull(argv[i], NULL, 10);
            } else {
                old_path = argv[i];
            }
        } else if (!new_path) {
            new_path = argv[i];
        } else {
            offset = strtoull(argv[i], NULL, 10);
        }
    }

    if (!device || !old_path || !new_path) {
        fprintf(stderr, "Error: rename requires <device> <old_path> <new_path>\n");
        return 1;
    }

    nxfs_block_device_t dev;
    nvl_volume_t nvl;
    nxfs_volume_t vol;
    nxfs_status_t st = open_volume(device, offset, &dev, &nvl, &vol);
    if (st != NXFS_OK) {
        fprintf(stderr, "Error: Cannot mount volume (%d)\n", st);
        return 1;
    }

    st = nxfs_file_rename(&vol, strip_prefix(old_path), strip_prefix(new_path));
    if (st != NXFS_OK) st = nxfs_dir_rename(&vol, strip_prefix(old_path), strip_prefix(new_path));

    if (st == NXFS_OK) {
        fprintf(stderr, "Renamed '%s' -> '%s'\n", old_path, new_path);
    } else {
        fprintf(stderr, "Error: Cannot rename '%s' -> '%s' (%d)\n", old_path, new_path, st);
    }

    close_volume(&vol, &nvl, &dev);
    return st != NXFS_OK ? 1 : 0;
}

/* ============================================================
 * check - Filesystem consistency check
 * ============================================================ */

static int cmd_check(int argc, char **argv)
{
    const char *device = NULL;
    int auto_fix = 0;
    int dry_run = 0;
    int verbose = 0;
    uint64_t offset = 0;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-a") == 0 || strcmp(argv[i], "--auto-fix") == 0)
            auto_fix = 1;
        else if (strcmp(argv[i], "-d") == 0 || strcmp(argv[i], "--dry-run") == 0)
            dry_run = 1;
        else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--verbose") == 0)
            verbose = 1;
        else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            fprintf(stderr, "Usage: %s check [options] <device> [offset]\n", argv[0]);
            fprintf(stderr, "\nOptions:\n");
            fprintf(stderr, "  -a, --auto-fix       Automatically fix errors\n");
            fprintf(stderr, "  -d, --dry-run        Check only, don't fix\n");
            fprintf(stderr, "  -v, --verbose        Verbose output\n");
            return 0;
        } else if (!device) {
            device = argv[i];
        } else {
            offset = strtoull(argv[i], NULL, 10);
        }
    }

    if (!device) {
        fprintf(stderr, "Error: No device specified\n");
        return 1;
    }

    fprintf(stderr, "NXFS Check: %s\n", device);
    fprintf(stderr, "  Mode: %s\n", dry_run ? "check-only" : (auto_fix ? "auto-fix" : "report-only"));

    nxfs_block_device_t dev;
    nvl_volume_t nvl;
    nxfs_volume_t vol;
    nxfs_status_t st = open_volume(device, offset, &dev, &nvl, &vol);
    if (st != NXFS_OK) {
        fprintf(stderr, "Error: Cannot mount volume (%d)\n", st);
        return 1;
    }

    nxfs_repair_report_t report;
    uint32_t flags = 0;
    if (dry_run) flags |= NXFS_REPAIR_DRY_RUN;
    if (auto_fix) flags |= NXFS_REPAIR_AUTO_FIX;
    if (verbose) flags |= NXFS_REPAIR_VERBOSE;

    st = nxfs_repair_check(&vol, flags, &report);
    if (st == NXFS_OK && report.total_errors == 0) {
        fprintf(stderr, "No errors found.\n");
    } else {
        fprintf(stderr, "Errors found:\n");
        fprintf(stderr, "  MFT corrupt:     %lu\n", (unsigned long)report.mft_corrupt);
        fprintf(stderr, "  Index corrupt:   %lu\n", (unsigned long)report.index_corrupt);
        fprintf(stderr, "  Bitmap corrupt:  %lu\n", (unsigned long)report.bitmap_corrupt);

        if (auto_fix && !dry_run) {
            fprintf(stderr, "\nFixing errors...\n");
            nxfs_repair_fix(&vol, flags, &report);
            fprintf(stderr, "Fixed:\n");
            fprintf(stderr, "  MFT fixed:       %lu\n", (unsigned long)report.mft_fixed);
            fprintf(stderr, "  Index fixed:     %lu\n", (unsigned long)report.index_fixed);
            fprintf(stderr, "  Bitmap fixed:    %lu\n", (unsigned long)report.bitmap_fixed);
        }
    }

    close_volume(&vol, &nvl, &dev);
    fprintf(stderr, "\nCheck complete.\n");
    return report.total_errors > 0 ? 1 : 0;
}

/* ============================================================
 * bench - Storage benchmark
 * ============================================================ */

static int cmd_bench(int argc, char **argv)
{
    const char *device = NULL;
    uint64_t size_mb = 64;
    uint32_t block_size = 4096;
    const char *type = "full";
    int repeat = 1;
    uint64_t offset = 0;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-s") == 0 || strcmp(argv[i], "--size") == 0) {
            if (i + 1 < argc) size_mb = strtoull(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "-b") == 0 || strcmp(argv[i], "--block") == 0) {
            if (i + 1 < argc) block_size = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-t") == 0 || strcmp(argv[i], "--type") == 0) {
            if (i + 1 < argc) type = argv[++i];
        } else if (strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "--repeat") == 0) {
            if (i + 1 < argc) repeat = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            fprintf(stderr, "Usage: %s bench [options] <device> [offset]\n", argv[0]);
            fprintf(stderr, "\nOptions:\n");
            fprintf(stderr, "  -s, --size SIZE      Test size in MB (default: 64)\n");
            fprintf(stderr, "  -b, --block SIZE     Block size in bytes (default: 4096)\n");
            fprintf(stderr, "  -t, --type TYPE      Test type: seq, random, full (default: full)\n");
            fprintf(stderr, "  -r, --repeat N       Repeat each test N times (default: 1)\n");
            return 0;
        } else if (!device) {
            device = argv[i];
        } else {
            offset = strtoull(argv[i], NULL, 10);
        }
    }

    if (!device) {
        fprintf(stderr, "Error: No device specified\n");
        return 1;
    }

    fprintf(stderr, "NXFS Storage Benchmark\n");
    fprintf(stderr, "======================\n");
    fprintf(stderr, "  Device: %s\n", device);
    fprintf(stderr, "  Type:   %s\n", type);
    fprintf(stderr, "  Size:   %lu MB\n", (unsigned long)size_mb);
    fprintf(stderr, "  Block:  %u bytes\n", block_size);
    fprintf(stderr, "  Repeat: %d\n\n", repeat);

    nxfs_block_device_t dev;
    nxfs_status_t st = nxfs_file_backend_open(&dev, device, offset * 512, 512);
    if (st != NXFS_OK) {
        fprintf(stderr, "Error: Cannot open device (%d)\n", st);
        return 1;
    }

    uint64_t test_size = size_mb * 1024 * 1024;
    if (test_size > dev.total_sectors * 512)
        test_size = dev.total_sectors * 512;

    nxfs_benchmark_result_t result;

    for (int r = 0; r < repeat; r++) {
        if (repeat > 1) fprintf(stderr, "Run %d/%d:\n", r + 1, repeat);

        if (strcmp(type, "seq") == 0) {
            nxfs_benchmark_seq_read(&dev, test_size, &result);
            nxfs_benchmark_print(&result);
            fprintf(stderr, "\n");
            nxfs_benchmark_seq_write(&dev, test_size, &result);
            nxfs_benchmark_print(&result);
        } else if (strcmp(type, "random") == 0) {
            nxfs_benchmark_random_read(&dev, test_size, block_size, &result);
            nxfs_benchmark_print(&result);
            fprintf(stderr, "\n");
            nxfs_benchmark_random_write(&dev, test_size, block_size, &result);
            nxfs_benchmark_print(&result);
        } else {
            nxfs_benchmark_full(&dev, &result);
            nxfs_benchmark_print(&result);
        }
        fprintf(stderr, "\n");
    }

    nxfs_file_backend_close(&dev);
    fprintf(stderr, "Benchmark complete.\n");
    return 0;
}

/* ============================================================
 * dump - Dump NVL/MFT structures
 * ============================================================ */

static int cmd_dump(int argc, char **argv)
{
    const char *device = NULL;
    uint64_t offset = 0;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            fprintf(stderr, "Usage: %s dump <device> [offset_sectors]\n", argv[0]);
            return 0;
        } else if (!device) {
            device = argv[i];
        } else {
            offset = strtoull(argv[i], NULL, 0);
        }
    }

    if (!device) {
        fprintf(stderr, "Error: No device specified\n");
        return 1;
    }

    nxfs_block_device_t dev;
    nxfs_status_t st = nxfs_file_backend_open(&dev, device, offset * 512, 512);
    if (st != NXFS_OK) { fprintf(stderr, "Cannot open device: %d\n", st); return 1; }

    nvl_volume_t nvl;
    st = nvl_open(&nvl, &dev, 0);
    if (st != NXFS_OK) { fprintf(stderr, "nvl_open failed: %d\n", st); nxfs_file_backend_close(&dev); return 1; }

    printf("Cluster size: %u\n", nvl.header.cluster_size);
    printf("Total sectors: %lu\n", (unsigned long)nvl.header.total_sectors);
    printf("MFT start: %lu\n", (unsigned long)nvl.header.mft_start);
    printf("MFT mirror: %lu\n", (unsigned long)nvl.header.mft_mirror_start);
    printf("Data start: %lu\n", (unsigned long)nvl.header.data_start);
    printf("Records per cluster: %u\n", nvl.header.cluster_size / 1024);

    nxfs_volume_t vol;
    st = nxfs_mount(&vol, &nvl);
    if (st != NXFS_OK) { fprintf(stderr, "nxfs_mount failed: %d\n", st); nvl_close(&nvl); nxfs_file_backend_close(&dev); return 1; }

    for (int ino = 5; ino <= 15; ino++) {
        uint8_t buf[1024];
        memset(buf, 0, 1024);
        st = nxfs_read_mft_record(&vol, ino, (mft_record_header_t *)buf);
        if (st != NXFS_OK) { printf("Ino=%d: read failed %d\n", ino, st); continue; }

        mft_record_header_t *rec = (mft_record_header_t *)buf;
        if (rec->magic != 0x45494C46) { printf("Ino=%d: bad magic 0x%08X\n", ino, rec->magic); continue; }

        printf("\nIno=%d: bytes_used=%u flags=0x%04X\n", ino, rec->bytes_used, rec->flags);

        uint16_t apos = rec->attrs_offset;
        while ((uint32_t)(apos + 8) <= rec->bytes_used) {
            nxfs_attr_header_t *a = (nxfs_attr_header_t *)(buf + apos);
            if (a->length < 16 || a->type == ATTR_END) break;
            printf("  attr type=0x%08X len=%u non_res=%u\n", a->type, a->length, a->non_resident);

            if (a->type == ATTR_INDEX_ROOT && !a->non_resident) {
                nxfs_index_root_header_t *ir = (nxfs_index_root_header_t *)((uint8_t *)a + sizeof(nxfs_attr_header_t));
                printf("    index_type=%u block_size=%u\n", ir->index_type, ir->index_block_size);
                if (ir->index_type == 0) {
                    uint8_t *entries = (uint8_t *)ir + sizeof(nxfs_index_root_header_t);
                    uint32_t esize = a->length - sizeof(nxfs_attr_header_t) - sizeof(nxfs_index_root_header_t);
                    uint32_t epos = 0, count = 0;
                    while (epos + sizeof(nxfs_index_entry_header_t) <= esize) {
                        nxfs_index_entry_header_t *ie = (nxfs_index_entry_header_t *)(entries + epos);
                        if (ie->entry_length == 0) break;
                        count++;
                        epos += ie->entry_length;
                    }
                    printf("    inline entries: %u\n", count);
                } else {
                    printf("    large index root (routing entries)\n");
                }
            }

            if (a->type == ATTR_INDEX_ALLOC && a->non_resident) {
                nxfs_attr_nonres_header_t *nr = (nxfs_attr_nonres_header_t *)((uint8_t *)a + sizeof(nxfs_attr_header_t));
                printf("    data_size=%lu runs_offset=%u\n", (unsigned long)nr->data_size, nr->data_runs_offset);
                uint8_t *runs = (uint8_t *)nr + nr->data_runs_offset;
                uint32_t rsize = a->length - sizeof(nxfs_attr_header_t) - nr->data_runs_offset;
                printf("    runs (%u bytes):", rsize);
                for (uint32_t i = 0; i < rsize && i < 48; i++) printf(" %02X", runs[i]);
                printf("\n");

                uint32_t p = 0;
                int64_t cur_cl = 0;
                while (p < rsize && runs[p] != 0) {
                    uint8_t hdr = runs[p++];
                    uint8_t rl = hdr & 0x0F;
                    uint8_t ol = (hdr >> 4) & 0x0F;
                    int64_t length = 0;
                    for (uint8_t j = 0; j < rl; j++) length |= (int64_t)runs[p++] << (j * 8);
                    int64_t delta = 0;
                    for (uint8_t j = 0; j < ol; j++) delta |= (int64_t)runs[p++] << (j * 8);
                    if (ol > 0 && (delta & ((int64_t)1 << (ol*8-1))))
                        delta -= ((int64_t)1 << (ol*8));
                    cur_cl += delta;
                    printf("    run: len=%ld delta=%ld abs_cl=%ld\n", (long)length, (long)delta, (long)cur_cl);
                }
            }

            apos += a->length;
        }
    }

    nxfs_unmount(&vol);
    nvl_close(&nvl);
    nxfs_file_backend_close(&dev);
    return 0;
}

/* ============================================================
 * remount - Verify remount integrity
 * ============================================================ */

static int cmd_remount(int argc, char **argv)
{
    const char *device = NULL;
    uint64_t offset = 0;
    int attempts = 3;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            fprintf(stderr, "Usage: %s remount [options] <device> [offset_sectors]\n", argv[0]);
            fprintf(stderr, "\nOptions:\n");
            fprintf(stderr, "  -n, --attempts NUM  Number of mount/unmount cycles (default: 3)\n");
            return 0;
        } else if (strcmp(argv[i], "-n") == 0 || strcmp(argv[i], "--attempts") == 0) {
            if (i + 1 < argc) attempts = atoi(argv[++i]);
        } else if (!device) {
            device = argv[i];
        } else {
            offset = strtoull(argv[i], NULL, 0);
        }
    }

    if (!device) {
        fprintf(stderr, "Error: No device specified\n");
        return 1;
    }

    int errors = 0;
    for (int attempt = 1; attempt <= attempts; attempt++) {
        fprintf(stderr, "=== ATTEMPT %d ===\n", attempt);
        nxfs_block_device_t dev;
        nxfs_status_t st = nxfs_file_backend_open(&dev, device, offset * 512, 512);
        if (st != NXFS_OK) { fprintf(stderr, "Cannot open device: %d\n", st); return 1; }

        nvl_volume_t nvl;
        st = nvl_open(&nvl, &dev, 0);
        if (st != NXFS_OK) { fprintf(stderr, "nvl_open failed: %d\n", st); nxfs_file_backend_close(&dev); return 1; }

        nxfs_volume_t vol;
        st = nxfs_mount(&vol, &nvl);
        if (st != NXFS_OK) { fprintf(stderr, "nxfs_mount failed: %d\n", st); nvl_close(&nvl); nxfs_file_backend_close(&dev); return 1; }

        nxfs_dir_handle_t *dh = NULL;
        const char *paths[] = { "/", "/Nebulon", "/Nebulon/System32" };
        for (int p = 0; p < 3; p++) {
            st = nxfs_dir_open(&vol, paths[p], &dh);
            if (st != NXFS_OK) { fprintf(stderr, "  [FAIL] Cannot open dir '%s': %d\n", paths[p], st); errors++; continue; }
            int count = 0;
            nxfs_dirent_t entry;
            while (nxfs_dir_read(dh, &entry) == NXFS_OK) count++;
            nxfs_dir_close(dh);
            if (count == 0) { fprintf(stderr, "  [FAIL] dir '%s': empty\n", paths[p]); errors++; }
            else fprintf(stderr, "  [OK] dir '%s': %d entries\n", paths[p], count);
        }

        nxfs_unmount(&vol);
        nvl_close(&nvl);
        nxfs_file_backend_close(&dev);
    }

    fprintf(stderr, "Result: %s\n", errors == 0 ? "PASS" : "FAIL");
    return errors > 0 ? 1 : 0;
}

/* ============================================================
 * Main - Command dispatch
 * ============================================================ */

static void usage(const char *prog)
{
    fprintf(stderr, "Usage: %s <command> [options]\n\n", prog);
    fprintf(stderr, "Commands:\n");
    fprintf(stderr, "  format     Format a partition as NXFS\n");
    fprintf(stderr, "  populate   Create default directory tree\n");
    fprintf(stderr, "  copy-in    Copy a local file into NXFS\n");
    fprintf(stderr, "  copy-out   Copy a file from NXFS to local\n");
    fprintf(stderr, "  rm         Remove files or directories\n");
    fprintf(stderr, "  ls         List directory contents\n");
    fprintf(stderr, "  cat        Print file contents to stdout\n");
    fprintf(stderr, "  mkdir      Create a directory\n");
    fprintf(stderr, "  rename     Rename a file or directory\n");
    fprintf(stderr, "  check      Filesystem consistency check\n");
    fprintf(stderr, "  bench      Storage benchmark\n");
    fprintf(stderr, "  dump       Dump NVL/MFT structures\n");
    fprintf(stderr, "  remount    Verify remount integrity\n");
    fprintf(stderr, "\nRun '%s <command> --help' for command-specific help.\n", prog);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        usage(argv[0]);
        return 1;
    }

    const char *cmd = argv[1];

    if (strcmp(cmd, "format") == 0 || strcmp(cmd, "fmt") == 0)
        return cmd_format(argc, argv);
    else if (strcmp(cmd, "populate") == 0 || strcmp(cmd, "pop") == 0)
        return cmd_populate(argc, argv);
    else if (strcmp(cmd, "copy-in") == 0 || strcmp(cmd, "cp-in") == 0 || strcmp(cmd, "cpin") == 0)
        return cmd_copy_in(argc, argv);
    else if (strcmp(cmd, "copy-out") == 0 || strcmp(cmd, "cp-out") == 0 || strcmp(cmd, "cpout") == 0)
        return cmd_copy_out(argc, argv);
    else if (strcmp(cmd, "rm") == 0 || strcmp(cmd, "del") == 0 || strcmp(cmd, "delete") == 0)
        return cmd_rm(argc, argv);
    else if (strcmp(cmd, "ls") == 0 || strcmp(cmd, "dir") == 0 || strcmp(cmd, "list") == 0)
        return cmd_ls(argc, argv);
    else if (strcmp(cmd, "cat") == 0 || strcmp(cmd, "read") == 0)
        return cmd_cat(argc, argv);
    else if (strcmp(cmd, "mkdir") == 0 || strcmp(cmd, "md") == 0)
        return cmd_mkdir(argc, argv);
    else if (strcmp(cmd, "rename") == 0 || strcmp(cmd, "mv") == 0)
        return cmd_rename(argc, argv);
    else if (strcmp(cmd, "check") == 0 || strcmp(cmd, "fsck") == 0)
        return cmd_check(argc, argv);
    else if (strcmp(cmd, "bench") == 0 || strcmp(cmd, "benchmark") == 0)
        return cmd_bench(argc, argv);
    else if (strcmp(cmd, "dump") == 0 || strcmp(cmd, "dump_nvl") == 0)
        return cmd_dump(argc, argv);
    else if (strcmp(cmd, "remount") == 0 || strcmp(cmd, "remount_check") == 0)
        return cmd_remount(argc, argv);
    else if (strcmp(cmd, "-h") == 0 || strcmp(cmd, "--help") == 0 || strcmp(cmd, "help") == 0) {
        usage(argv[0]);
        return 0;
    } else {
        fprintf(stderr, "Unknown command: %s\n\n", cmd);
        usage(argv[0]);
        return 1;
    }
}
