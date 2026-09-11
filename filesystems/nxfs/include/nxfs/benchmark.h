/*
 * benchmark.h - Storage Benchmark Tool (STEP 3.23)
 */

#ifndef NXFS_BENCHMARK_H
#define NXFS_BENCHMARK_H

#include "nxfs.h"
#include "block.h"

/* Benchmark results */
typedef struct {
    uint64_t    seq_read_speed;     /* Bytes/sec */
    uint64_t    seq_write_speed;
    uint64_t    random_read_iops;
    uint64_t    random_write_iops;
    uint64_t    latency_min_ns;
    uint64_t    latency_max_ns;
    uint64_t    latency_avg_ns;
    uint64_t    total_bytes_read;
    uint64_t    total_bytes_written;
    uint64_t    elapsed_ms;
} nxfs_benchmark_result_t;

/* Benchmark operations */
nxfs_status_t nxfs_benchmark_seq_read(nxfs_block_device_t *dev, uint64_t size,
                                       nxfs_benchmark_result_t *result);
nxfs_status_t nxfs_benchmark_seq_write(nxfs_block_device_t *dev, uint64_t size,
                                        nxfs_benchmark_result_t *result);
nxfs_status_t nxfs_benchmark_random_read(nxfs_block_device_t *dev, uint64_t size,
                                          uint32_t block_size, nxfs_benchmark_result_t *result);
nxfs_status_t nxfs_benchmark_random_write(nxfs_block_device_t *dev, uint64_t size,
                                           uint32_t block_size, nxfs_benchmark_result_t *result);
nxfs_status_t nxfs_benchmark_full(nxfs_block_device_t *dev, nxfs_benchmark_result_t *result);
void          nxfs_benchmark_print(const nxfs_benchmark_result_t *result);

#endif /* NXFS_BENCHMARK_H */
