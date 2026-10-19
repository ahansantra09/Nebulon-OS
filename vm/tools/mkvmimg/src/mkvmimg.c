/*
 * mkvmimg.c - command bodies for the VM disk image tool.  The
 * heavy lifting lives in vm/src/vmimg.c (GPT) and vm/src/vmfat.c
 * (FAT32 EFI volume).
 */

#include "mkvmimg.h"
#include "vmimg.h"
#include "vmfat.h"

#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>

int
mkvmimg_cmd_create(const char *path)
{
    char err[256] = "";
    VMIMAGE_INFO info;

    if (vmimg_create(path, err, sizeof(err)) != 0)
    {
        fprintf(stderr, "error: create failed: %s\n", err);
        return 1;
    }
    printf("created %s\n", path);

    if (vmimg_info(path, &info, err, sizeof(err)) != 0)
    {
        fprintf(stderr, "error: created but unreadable: %s\n", err);
        return 1;
    }
    printf("  capacity   : %llu bytes (%llu sectors)\n",
           (unsigned long long)info.total_sectors * VMIMG_SECTOR,
           (unsigned long long)info.total_sectors);
    {
        int i;

        for (i = 0; i < info.part_count; i++)
        {
            char guid[37];

            vmimg_guid_str(info.parts[i].type, guid);
            printf("  %-6s  %10llu sectors (%llu bytes)  type %s\n",
                   info.parts[i].name,
                   (unsigned long long)info.parts[i].size_sectors,
                   (unsigned long long)info.parts[i].size_sectors *
                   VMIMG_SECTOR,
                   guid);
        }
    }
    printf("  EFI is FAT32 formatted; SYSTEM is left unformatted\n");
    printf("  (sparse: only GPT metadata and the EFI volume are "
           "allocated)\n");
    return 0;
}

int
mkvmimg_cmd_verify(const char *path)
{
    char err[256] = "";

    if (vmimg_verify(path, err, sizeof(err)) != 0)
    {
        fprintf(stderr, "error: %s\n", err);
        return 1;
    }
    printf("verify OK: %s\n", path);
    printf("  25 GiB-class GPT image, 2 partitions "
           "(EFI 1 GiB FAT32, SYSTEM 24 GiB unformatted)\n");
    return 0;
}

int
mkvmimg_cmd_info(const char *path)
{
    char err[256] = "";
    VMIMAGE_INFO info;
    char guid[37];
    int i;

    if (vmimg_info(path, &info, err, sizeof(err)) != 0)
    {
        fprintf(stderr, "error: %s\n", err);
        return 1;
    }

    vmimg_guid_str(info.disk_guid, guid);
    printf("image          : %s\n", path);
    printf("disk guid      : %s\n", guid);
    printf("total sectors  : %llu\n",
           (unsigned long long)info.total_sectors);
    printf("total bytes    : %llu\n",
           (unsigned long long)info.total_sectors * VMIMG_SECTOR);
    printf("partitions     : %d\n", info.part_count);
    for (i = 0; i < info.part_count; i++)
    {
        char tguid[37];

        vmimg_guid_str(info.parts[i].type, tguid);
        printf("  [%d] %-6s first_lba=%llu last_lba=%llu "
               "sectors=%llu bytes=%llu\n"
               "       type=%s\n",
               i, info.parts[i].name,
               (unsigned long long)info.parts[i].first_lba,
               (unsigned long long)info.parts[i].last_lba,
               (unsigned long long)info.parts[i].size_sectors,
               (unsigned long long)info.parts[i].size_sectors *
               VMIMG_SECTOR,
               tguid);
    }
    return 0;
}
