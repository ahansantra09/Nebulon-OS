#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include "nbdrv.h"

static int tests_passed = 0;
static int tests_failed = 0;

#define TEST(name) printf("  TEST: %s ... ", name)
#define PASS() do { printf("PASS\n"); tests_passed++; } while(0)
#define FAIL(msg) do { printf("FAIL: %s\n", msg); tests_failed++; } while(0)

void test_lock(void) {
    TEST("lock init/acquire/release/try");
    NB_LOCK lock;
    nb_lock_init(&lock);
    assert(lock.state == 0);
    nb_lock_acquire(&lock);
    assert(lock.state == 1);
    nb_lock_release(&lock);
    assert(lock.state == 0);
    assert(nb_lock_try_acquire(&lock) == 1);
    assert(nb_lock_try_acquire(&lock) == 0);
    nb_lock_release(&lock);
    PASS();
}

void test_ring_buffer(void) {
    TEST("ring buffer write/read/count");
    uint8_t buf[16];
    NB_RING_BUFFER rb;
    nb_ring_buffer_init(&rb, buf, 16);
    assert(nb_ring_buffer_is_empty(&rb));
    assert(nb_ring_buffer_count(&rb) == 0);
    uint8_t wdata[] = {1,2,3,4,5};
    assert(nb_ring_buffer_write(&rb, wdata, 5) == 1);
    assert(nb_ring_buffer_count(&rb) == 5);
    assert(!nb_ring_buffer_is_empty(&rb));
    uint8_t rdata[5];
    assert(nb_ring_buffer_read(&rb, rdata, 5) == 1);
    assert(rdata[0] == 1 && rdata[4] == 5);
    assert(nb_ring_buffer_is_empty(&rb));
    PASS();
}

void test_crc32(void) {
    TEST("CRC32 calculation");
    const char *data = "Hello, Nebulon-OS!";
    uint32_t crc = nb_crc32(data, strlen(data));
    assert(crc != 0);
    uint32_t crc2 = nb_crc32(data, strlen(data));
    assert(crc == crc2);
    const char *diff = "Hello, Nebulon-OS?";
    uint32_t crc3 = nb_crc32(diff, strlen(diff));
    assert(crc != crc3);
    PASS();
}

void test_driver(void) {
    TEST("driver create/destroy");
    NB_DRIVER_OBJECT *drv = NULL;
    NB_STATUS s = nb_driver_create(&drv, "test_driver", NULL, 0);
    assert(s == NB_STATUS_SUCCESS);
    assert(drv != NULL);
    assert(strcmp(drv->name, "test_driver") == 0);
    assert(drv->started == 0);
    NB_DISPATCH_TABLE dt = {0};
    s = nb_driver_register(drv, &dt);
    assert(s == NB_STATUS_SUCCESS);
    assert(drv->started == 1);
    s = nb_driver_destroy(drv);
    assert(s == NB_STATUS_SUCCESS);
    PASS();
}

void test_device(void) {
    TEST("device create/destroy/find");
    NB_DRIVER_OBJECT *drv = NULL;
    nb_driver_create(&drv, "drv", NULL, 0);
    NB_DEVICE_OBJECT *dev1 = NULL, *dev2 = NULL;
    nb_device_create(drv, &dev1, "dev1", 0);
    nb_device_create(drv, &dev2, "dev2", 0);
    assert(drv->device_count == 2);
    NB_DEVICE_OBJECT *found = nb_device_find_by_id(drv, dev1->device_id);
    assert(found == dev1);
    assert(nb_device_find_by_id(drv, 99999) == NULL);
    nb_device_destroy(dev1);
    nb_device_destroy(dev2);
    nb_driver_destroy(drv);
    PASS();
}

void test_queue(void) {
    TEST("queue create/insert/remove/cancel");
    NB_REQUEST_QUEUE *q = NULL;
    nb_queue_create(&q, 8, 0, NULL, NULL);
    assert(nb_queue_count(q) == 0);
    NB_REQUEST *r1, *r2;
    nb_request_create(&r1, NB_IRP_MJ_READ, NULL, 0);
    nb_request_create(&r2, NB_IRP_MJ_WRITE, NULL, 0);
    nb_queue_insert(q, r1);
    nb_queue_insert(q, r2);
    assert(nb_queue_count(q) == 2);
    NB_REQUEST *out = NULL;
    nb_queue_remove(q, &out);
    assert(out == r1);
    assert(nb_queue_count(q) == 1);
    nb_queue_cancel_all(q);
    assert(nb_queue_count(q) == 0);
    nb_queue_destroy(q);
    PASS();
}

void test_request(void) {
    TEST("request create/complete/cancel");
    NB_REQUEST *req = NULL;
    NB_STATUS s = nb_request_create(&req, NB_IRP_MJ_DEVICE_CONTROL, NULL, 4096);
    assert(s == NB_STATUS_SUCCESS);
    assert(req->status == NB_STATUS_PENDING);
    assert(req->major_function == NB_IRP_MJ_DEVICE_CONTROL);
    s = nb_request_complete(req, NB_STATUS_SUCCESS, 100);
    assert(s == NB_STATUS_SUCCESS);
    assert(req->completed == 1);
    assert(req->bytes_transferred == 100);
    NB_REQUEST *req2;
    nb_request_create(&req2, NB_IRP_MJ_READ, NULL, 0);
    nb_request_cancel(req2);
    assert(req2->status == NB_STATUS_CANCELLED);
    free(req);
    free(req2);
    PASS();
}

void test_dma(void) {
    TEST("DMA create/setup/abort/destroy");
    NB_DMA_ENGINE *e = NULL;
    nb_dma_create(&e, 4, 4096);
    assert(e != NULL);
    uint8_t buf[256];
    nb_dma_setup_transfer(e, buf, 0x1000, 256);
    assert(e->current_transfer == 1);
    nb_dma_start_transfer(e);
    assert(e->active == 1);
    assert(e->descriptors[0].status == NB_DMA_STATUS_ACTIVE);
    nb_dma_abort_transfer(e);
    assert(e->active == 0);
    nb_dma_destroy(e);
    PASS();
}

void test_power(void) {
    TEST("power get/set state");
    NB_DRIVER_OBJECT *drv;
    nb_driver_create(&drv, "drv", NULL, 0);
    NB_DEVICE_OBJECT *dev;
    nb_device_create(drv, &dev, "dev", 0);
    NB_POWER_STATE st;
    nb_power_get_state(dev, &st);
    assert(st == NB_POWER_D0);
    nb_power_set_state(dev, NB_POWER_D3);
    nb_power_get_state(dev, &st);
    assert(st == NB_POWER_D3);
    nb_device_destroy(dev);
    nb_driver_destroy(drv);
    PASS();
}

int main(void) {
    printf("=== nbdrv tests ===\n");
    test_lock();
    test_ring_buffer();
    test_crc32();
    test_driver();
    test_device();
    test_queue();
    test_request();
    test_dma();
    test_power();
    printf("\nResults: %d passed, %d failed\n", tests_passed, tests_failed);
    return tests_failed > 0 ? 1 : 0;
}
