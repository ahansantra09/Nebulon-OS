/*
 * mutex.h - Thread Safety Primitives for NXFS
 *
 * Thin wrapper around pthreads mutexes for protecting shared state
 * in concurrent access scenarios.
 */

#ifndef NXFS_MUTEX_H
#define NXFS_MUTEX_H

#include <pthread.h>

typedef pthread_mutex_t nxfs_mutex_t;

#define NXFS_MUTEX_INITIALIZER PTHREAD_MUTEX_INITIALIZER

static inline void nxfs_mutex_init(nxfs_mutex_t *m)
{
    pthread_mutex_init(m, NULL);
}

static inline void nxfs_mutex_destroy(nxfs_mutex_t *m)
{
    pthread_mutex_destroy(m);
}

static inline void nxfs_mutex_lock(nxfs_mutex_t *m)
{
    pthread_mutex_lock(m);
}

static inline void nxfs_mutex_unlock(nxfs_mutex_t *m)
{
    pthread_mutex_unlock(m);
}

#endif /* NXFS_MUTEX_H */
