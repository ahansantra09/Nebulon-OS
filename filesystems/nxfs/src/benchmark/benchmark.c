/*
 * benchmark.c - Storage Benchmark Tool (STEP 3.23)
 */

#include "nxfs/benchmark.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static uint64_t get_timestamp_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

nxfs_status_t nxfs_benchmark_seq_read(nxfs_block_device_t *dev, uint64_t size,
                                       nxfs_benchmark_result_t *result)
{
    if (!dev || !result)
        return NXFS_ERR_INVAL;

    memset(result, 0, sizeof(nxfs_benchmark_result_t));

    uint32_t sector_size = dev->sector_size;
    uint32_t sectors_per = 256;  /* 128KB per read */
    uint64_t total_sectors = size / sector_size;
    uint64_t read_sectors = 0;

    void *buf = malloc(sectors_per * sector_size);
    if (!buf)
        return NXFS_ERR_NOMEM;

    uint64_t start = get_timestamp_ms();

    while (read_sectors < total_sectors) {
        uint32_t to_read = sectors_per;
        if (read_sectors + to_read > total_sectors)
            to_read = (uint32_t)(total_sectors - read_sectors);

        nxfs_block_read(dev, read_sectors, to_read, buf);
        read_sectors += to_read;
        result->total_bytes_read += to_read * sector_size;
    }

    uint64_t end = get_timestamp_ms();
    result->elapsed_ms = end - start;

    if (result->elapsed_ms > 0)
        result->seq_read_speed = result->total_bytes_read * 1000 / result->elapsed_ms;

    free(buf);
    return NXFS_OK;
}

nxfs_status_t nxfs_benchmark_seq_write(nxfs_block_device_t *dev, uint64_t size,
                                        nxfs_benchmark_result_t *result)
{
    if (!dev || !result)
        return NXFS_ERR_INVAL;

    memset(result, 0, sizeof(nxfs_benchmark_result_t));

    uint32_t sector_size = dev->sector_size;
    uint32_t sectors_per = 256;
    uint64_t total_sectors = size / sector_size;
    uint64_t written = 0;

    void *buf = malloc(sectors_per * sector_size);
    if (!buf)
        return NXFS_ERR_NOMEM;

    memset(buf, 0xAB, sectors_per * sector_size);

    uint64_t start = get_timestamp_ms();

    while (written < total_sectors) {
        uint32_t to_write = sectors_per;
        if (written + to_write > total_sectors)
            to_write = (uint32_t)(total_sectors - written);

        nxfs_block_write(dev, written, to_write, buf);
        written += to_write;
        result->total_bytes_written += to_write * sector_size;
    }

    uint64_t end = get_timestamp_ms();
    result->elapsed_ms = end - start;

    if (result->elapsed_ms > 0)
        result->seq_write_speed = result->total_bytes_written * 1000 / result->elapsed_ms;

    free(buf);
    return NXFS_OK;
}

nxfs_status_t nxfs_benchmark_random_read(nxfs_block_device_t *dev, uint64_t size,
                                          uint32_t block_size, nxfs_benchmark_result_t *result)
{
    if (!dev || !result)
        return NXFS_ERR_INVAL;

    memset(result, 0, sizeof(nxfs_benchmark_result_t));

    uint32_t sector_size = dev->sector_size;
    uint32_t sectors = block_size / sector_size;
    uint64_t total_ops = size / block_size;
    uint64_t ops_done = 0;

    void *buf = malloc(block_size);
    if (!buf)
        return NXFS_ERR_NOMEM;

    uint64_t start = get_timestamp_ms();

    while (ops_done < total_ops) {
        uint64_t lba = (ops_done * 7919) % (dev->total_sectors - sectors);
        nxfs_block_read(dev, lba, sectors, buf);
        ops_done++;
        result->total_bytes_read += block_size;
    }

    uint64_t end = get_timestamp_ms();
    result->elapsed_ms = end - start;

    if (result->elapsed_ms > 0) {
        result->random_read_iops = ops_done * 1000 / result->elapsed_ms;
        result->seq_read_speed = result->total_bytes_read * 1000 / result->elapsed_ms;
    }

    free(buf);
    return NXFS_OK;
}

nxfs_status_t nxfs_benchmark_random_write(nxfs_block_device_t *dev, uint64_t size,
                                           uint32_t block_size, nxfs_benchmark_result_t *result)
{
    if (!dev || !result)
        return NXFS_ERR_INVAL;

    memset(result, 0, sizeof(nxfs_benchmark_result_t));

    uint32_t sector_size = dev->sector_size;
    uint32_t sectors = block_size / sector_size;
    uint64_t total_ops = size / block_size;
    uint64_t ops_done = 0;

    void *buf = malloc(block_size);
    if (!buf)
        return NXFS_ERR_NOMEM;

    memset(buf, 0xCD, block_size);

    uint64_t start = get_timestamp_ms();

    while (ops_done < total_ops) {
        uint64_t lba = (ops_done * 7919) % (dev->total_sectors - sectors);
        nxfs_block_write(dev, lba, sectors, buf);
        ops_done++;
        result->total_bytes_written += block_size;
    }

    uint64_t end = get_timestamp_ms();
    result->elapsed_ms = end - start;

    if (result->elapsed_ms > 0) {
        result->random_write_iops = ops_done * 1000 / result->elapsed_ms;
        result->seq_write_speed = result->total_bytes_written * 1000 / result->elapsed_ms;
    }

    free(buf);
    return NXFS_OK;
}

nxfs_status_t nxfs_benchmark_full(nxfs_block_device_t *dev, nxfs_benchmark_result_t *result)
{
    if (!dev || !result)
        return NXFS_ERR_INVAL;

    memset(result, 0, sizeof(nxfs_benchmark_result_t));

    nxfs_benchmark_result_t tmp;

    nxfs_benchmark_seq_read(dev, 64 * 1024 * 1024, &tmp);
    result->seq_read_speed = tmp.seq_read_speed;

    nxfs_benchmark_seq_write(dev, 64 * 1024 * 1024, &tmp);
    result->seq_write_speed = tmp.seq_write_speed;

    nxfs_benchmark_random_read(dev, 64 * 1024 * 1024, 4096, &tmp);
    result->random_read_iops = tmp.random_read_iops;

    nxfs_benchmark_random_write(dev, 64 * 1024 * 1024, 4096, &tmp);
    result->random_write_iops = tmp.random_write_iops;

    return NXFS_OK;
}

void nxfs_benchmark_print(const nxfs_benchmark_result_t *result)
{
    if (!result)
        return;

    printf("NXFS Storage Benchmark Results\n");
    printf("==============================\n");
    printf("Sequential Read:    %lu MB/s\n", result->seq_read_speed / (1024 * 1024));
    printf("Sequential Write:   %lu MB/s\n", result->seq_write_speed / (1024 * 1024));
    printf("Random Read IOPS:   %lu\n", result->random_read_iops);
    printf("Random Write IOPS:  %lu\n", result->random_write_iops);
    printf("Total Read:         %lu MB\n", result->total_bytes_read / (1024 * 1024));
    printf("Total Written:      %lu MB\n", result->total_bytes_written / (1024 * 1024));
    printf("Elapsed:            %lu ms\n", result->elapsed_ms);
}
