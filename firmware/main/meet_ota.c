/**
 * @file meet_ota.c
 * @brief Shared OTA slot writer for BLE and USB CDC firmware updates.
 */

#include "meet_ota.h"

#include <string.h>

#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"

static const char *TAG = "meet_ota";

enum {
  MEET_OTA_JOB_START = 1,
  MEET_OTA_JOB_WRITE,
  MEET_OTA_JOB_COMMIT,
  MEET_OTA_JOB_ABORT,
};

typedef struct {
  uint8_t op;
  uint8_t wait;
  uint32_t size;
  uint32_t offset;
  uint16_t len;
  uint8_t sha[MEET_FOB_OTA_SHA_LEN];
  uint8_t data[MEET_FOB_OTA_DATA_MAX];
} meet_ota_job_t;

static meet_ota_event_cb_t s_on_event;
static meet_fob_ota_status_t s_status;
static QueueHandle_t s_jobs;
static SemaphoreHandle_t s_lock;
static SemaphoreHandle_t s_submit;
static SemaphoreHandle_t s_done;
static bool s_job_ok;
static bool s_busy;
static esp_ota_handle_t s_handle;
static const esp_partition_t *s_part;
static mbedtls_sha256_context s_sha;
static uint8_t s_expect_sha[MEET_FOB_OTA_SHA_LEN];
static bool s_sha_open;
static bool s_handle_open;
static volatile bool s_abort_req;
static meet_ota_job_t s_stage;

static void meet_ota_do_abort_locked(void);

static void meet_ota_lock(void) {
  if (s_lock != NULL) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
  }
}

static void meet_ota_unlock(void) {
  if (s_lock != NULL) {
    xSemaphoreGive(s_lock);
  }
}

/** Copy status and notify listeners without holding the snapshot lock. */
static void meet_ota_emit_locked(void) {
  meet_fob_ota_status_t snap;
  if (s_status.size > 0) {
    uint32_t pct = (s_status.received * 100u) / s_status.size;
    s_status.percent = (uint8_t)(pct > 100u ? 100u : pct);
  } else {
    s_status.percent = 0;
  }
  snap = s_status;
  meet_ota_unlock();
  if (s_on_event != NULL) {
    s_on_event(&snap);
  }
  meet_ota_lock();
}

static void meet_ota_set_locked(uint8_t state, uint8_t err) {
  s_status.state = state;
  s_status.err = err;
  meet_ota_emit_locked();
}

static void meet_ota_close_locked(void) {
  if (s_handle_open) {
    (void)esp_ota_abort(s_handle);
    s_handle_open = false;
  }
  if (s_sha_open) {
    mbedtls_sha256_free(&s_sha);
    s_sha_open = false;
  }
  s_part = NULL;
  s_handle = 0;
}

static void meet_ota_fail_locked(uint8_t err) {
  meet_ota_close_locked();
  s_status.received = 0;
  s_busy = false;
  meet_ota_set_locked(MEET_FOB_OTA_STATE_ERROR, err);
}

static bool meet_ota_do_start(const meet_ota_job_t *job) {
  const esp_partition_t *part;
  esp_ota_handle_t handle = 0;
  esp_err_t err;

  meet_ota_lock();
  if (!meet_fob_ota_size_valid(job->size)) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_SIZE);
    meet_ota_unlock();
    return false;
  }
  if (s_handle_open || s_status.state == MEET_FOB_OTA_STATE_READY ||
      s_status.state == MEET_FOB_OTA_STATE_WRITING ||
      s_status.state == MEET_FOB_OTA_STATE_VERIFY) {
    meet_ota_unlock();
    return false;
  }
  meet_ota_close_locked();
  part = esp_ota_get_next_update_partition(NULL);
  if (part == NULL) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_WRITE);
    meet_ota_unlock();
    return false;
  }
  s_part = part;
  s_busy = true;
  s_status.size = job->size;
  s_status.received = 0;
  meet_ota_set_locked(MEET_FOB_OTA_STATE_IDLE, MEET_FOB_OTA_ERR_NONE);
  meet_ota_unlock();

  ESP_LOGI(TAG, "erase %s size=%u", part->label, (unsigned)job->size);
  err = esp_ota_begin(part, job->size, &handle);

  meet_ota_lock();
  if (s_abort_req) {
    if (err == ESP_OK) {
      (void)esp_ota_abort(handle);
    }
    meet_ota_do_abort_locked();
    meet_ota_unlock();
    return false;
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_ota_begin %s", esp_err_to_name(err));
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_WRITE);
    meet_ota_unlock();
    return false;
  }
  s_handle = handle;
  s_handle_open = true;
  mbedtls_sha256_init(&s_sha);
  if (mbedtls_sha256_starts(&s_sha, 0) != 0) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_HASH);
    meet_ota_unlock();
    return false;
  }
  s_sha_open = true;
  memcpy(s_expect_sha, job->sha, MEET_FOB_OTA_SHA_LEN);
  s_status.size = job->size;
  s_status.received = 0;
  meet_ota_set_locked(MEET_FOB_OTA_STATE_READY, MEET_FOB_OTA_ERR_NONE);
  meet_ota_unlock();
  return true;
}

static bool meet_ota_do_write(const meet_ota_job_t *job) {
  esp_ota_handle_t handle;
  uint8_t data[MEET_FOB_OTA_DATA_MAX];
  uint16_t len;
  esp_err_t err;

  meet_ota_lock();
  if (!s_handle_open || (s_status.state != MEET_FOB_OTA_STATE_READY &&
                         s_status.state != MEET_FOB_OTA_STATE_WRITING)) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_STATE);
    meet_ota_unlock();
    return false;
  }
  if (job->len == 0 || job->len > MEET_FOB_OTA_DATA_MAX) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_WRITE);
    meet_ota_unlock();
    return false;
  }
  if (job->offset != s_status.received ||
      (s_status.received + job->len) > s_status.size) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_OFFSET);
    meet_ota_unlock();
    return false;
  }
  if (s_status.received == 0 && job->data[0] != 0xE9u) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_WRITE);
    meet_ota_unlock();
    return false;
  }
  handle = s_handle;
  len = job->len;
  memcpy(data, job->data, len);
  meet_ota_unlock();

  err = esp_ota_write(handle, data, len);

  meet_ota_lock();
  if (s_abort_req) {
    meet_ota_do_abort_locked();
    meet_ota_unlock();
    return false;
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_ota_write %s", esp_err_to_name(err));
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_WRITE);
    meet_ota_unlock();
    return false;
  }
  if (mbedtls_sha256_update(&s_sha, data, len) != 0) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_HASH);
    meet_ota_unlock();
    return false;
  }
  s_status.received += len;
  meet_ota_set_locked(MEET_FOB_OTA_STATE_WRITING, MEET_FOB_OTA_ERR_NONE);
  meet_ota_unlock();
  return true;
}

static bool meet_ota_do_commit(void) {
  uint8_t digest[MEET_FOB_OTA_SHA_LEN];
  esp_ota_handle_t handle;
  const esp_partition_t *part;
  esp_err_t err;

  meet_ota_lock();
  if (!s_handle_open || s_status.received != s_status.size) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_STATE);
    meet_ota_unlock();
    return false;
  }
  handle = s_handle;
  part = s_part;
  meet_ota_set_locked(MEET_FOB_OTA_STATE_VERIFY, MEET_FOB_OTA_ERR_NONE);
  meet_ota_unlock();

  if (mbedtls_sha256_finish(&s_sha, digest) != 0) {
    meet_ota_lock();
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_HASH);
    meet_ota_unlock();
    return false;
  }

  meet_ota_lock();
  mbedtls_sha256_free(&s_sha);
  s_sha_open = false;
  if (memcmp(digest, s_expect_sha, MEET_FOB_OTA_SHA_LEN) != 0) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_HASH);
    meet_ota_unlock();
    return false;
  }
  meet_ota_unlock();

  err = esp_ota_end(handle);

  meet_ota_lock();
  s_handle_open = false;
  if (s_abort_req) {
    meet_ota_do_abort_locked();
    meet_ota_unlock();
    return false;
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_ota_end %s", esp_err_to_name(err));
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_COMMIT);
    meet_ota_unlock();
    return false;
  }
  meet_ota_unlock();

  err = esp_ota_set_boot_partition(part);

  meet_ota_lock();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "set boot %s", esp_err_to_name(err));
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_COMMIT);
    meet_ota_unlock();
    return false;
  }
  meet_ota_set_locked(MEET_FOB_OTA_STATE_REBOOT, MEET_FOB_OTA_ERR_NONE);
  meet_ota_unlock();
  ESP_LOGI(TAG, "OTA complete, rebooting");
  vTaskDelay(pdMS_TO_TICKS(400));
  esp_restart();
  return true;
}

static void meet_ota_do_abort_locked(void) {
  meet_ota_close_locked();
  s_status.received = 0;
  s_status.size = 0;
  s_busy = false;
  s_abort_req = false;
  meet_ota_set_locked(MEET_FOB_OTA_STATE_IDLE, MEET_FOB_OTA_ERR_NONE);
}

static void meet_ota_task(void *arg) {
  (void)arg;
  meet_ota_job_t *job = NULL;
  for (;;) {
    if (xQueueReceive(s_jobs, &job, portMAX_DELAY) != pdTRUE || job == NULL) {
      continue;
    }
    if (s_abort_req && job->op != MEET_OTA_JOB_ABORT) {
      meet_ota_lock();
      meet_ota_do_abort_locked();
      meet_ota_unlock();
      s_job_ok = false;
    } else {
      switch (job->op) {
      case MEET_OTA_JOB_START:
        s_job_ok = meet_ota_do_start(job);
        break;
      case MEET_OTA_JOB_WRITE:
        s_job_ok = meet_ota_do_write(job);
        break;
      case MEET_OTA_JOB_COMMIT:
        s_job_ok = meet_ota_do_commit();
        break;
      case MEET_OTA_JOB_ABORT:
        meet_ota_lock();
        meet_ota_do_abort_locked();
        meet_ota_unlock();
        s_job_ok = true;
        break;
      default:
        s_job_ok = false;
        break;
      }
    }
    if (s_abort_req) {
      meet_ota_lock();
      meet_ota_do_abort_locked();
      meet_ota_unlock();
    }
    if (job->wait) {
      xSemaphoreGive(s_done);
    } else if (s_submit != NULL) {
      xSemaphoreGive(s_submit);
    }
  }
}

static void meet_ota_stage_clear(uint8_t op) {
  memset(&s_stage, 0, sizeof(s_stage));
  s_stage.op = op;
}

void meet_ota_init(meet_ota_event_cb_t on_event) {
  s_on_event = on_event;
  memset(&s_status, 0, sizeof(s_status));
  s_lock = xSemaphoreCreateMutex();
  /* Binary semaphore: BLE/CDC submitters take it, the worker may give it. */
  s_submit = xSemaphoreCreateBinary();
  if (s_submit != NULL) {
    xSemaphoreGive(s_submit);
  }
  s_done = xSemaphoreCreateBinary();
  s_jobs = xQueueCreate(1, sizeof(meet_ota_job_t *));
  const BaseType_t ok = xTaskCreatePinnedToCore(meet_ota_task, "meet_ota", 8192,
                                                NULL, 6, NULL, 0);
  if (s_lock == NULL || s_submit == NULL || s_done == NULL || s_jobs == NULL ||
      ok != pdPASS) {
    ESP_LOGE(TAG, "OTA worker init failed");
  }
}

void meet_ota_confirm_boot(void) {
  const esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
  if (err != ESP_OK && err != ESP_ERR_OTA_ROLLBACK_INVALID_STATE) {
    ESP_LOGW(TAG, "mark valid %s", esp_err_to_name(err));
  }
}

bool meet_ota_active(void) {
  return s_busy || s_status.state == MEET_FOB_OTA_STATE_READY ||
         s_status.state == MEET_FOB_OTA_STATE_WRITING ||
         s_status.state == MEET_FOB_OTA_STATE_VERIFY ||
         s_status.state == MEET_FOB_OTA_STATE_REBOOT;
}

void meet_ota_get_status(meet_fob_ota_status_t *status) {
  if (status == NULL) {
    return;
  }
  meet_ota_lock();
  *status = s_status;
  meet_ota_unlock();
}

bool meet_ota_start(uint32_t size, const uint8_t sha256[MEET_FOB_OTA_SHA_LEN]) {
  if (sha256 == NULL || !meet_fob_ota_size_valid(size) || s_submit == NULL) {
    return false;
  }
  if (xSemaphoreTake(s_submit, pdMS_TO_TICKS(60000)) != pdTRUE) {
    return false;
  }
  meet_ota_stage_clear(MEET_OTA_JOB_START);
  s_stage.size = size;
  memcpy(s_stage.sha, sha256, MEET_FOB_OTA_SHA_LEN);
  s_abort_req = false;
  s_stage.wait = 1;
  bool ok = false;
  meet_ota_job_t *job = &s_stage;
  if (xQueueSend(s_jobs, &job, pdMS_TO_TICKS(60000)) == pdTRUE &&
      xSemaphoreTake(s_done, pdMS_TO_TICKS(60000)) == pdTRUE) {
    ok = s_job_ok;
  }
  xSemaphoreGive(s_submit);
  return ok;
}

bool meet_ota_start_async(uint32_t size,
                          const uint8_t sha256[MEET_FOB_OTA_SHA_LEN]) {
  if (sha256 == NULL || !meet_fob_ota_size_valid(size) || s_submit == NULL) {
    return false;
  }
  if (xSemaphoreTake(s_submit, 0) != pdTRUE) {
    return false;
  }
  meet_ota_stage_clear(MEET_OTA_JOB_START);
  s_stage.size = size;
  memcpy(s_stage.sha, sha256, MEET_FOB_OTA_SHA_LEN);
  s_abort_req = false;
  s_busy = true;
  s_stage.wait = 0;
  meet_ota_job_t *job = &s_stage;
  if (xQueueSend(s_jobs, &job, 0) != pdTRUE) {
    s_busy = false;
    xSemaphoreGive(s_submit);
    return false;
  }
  return true;
}

bool meet_ota_write(uint32_t offset, const uint8_t *data, uint16_t len) {
  if (data == NULL || len == 0 || len > MEET_FOB_OTA_DATA_MAX ||
      s_submit == NULL) {
    return false;
  }
  if (xSemaphoreTake(s_submit, pdMS_TO_TICKS(10000)) != pdTRUE) {
    return false;
  }
  meet_ota_stage_clear(MEET_OTA_JOB_WRITE);
  s_stage.offset = offset;
  s_stage.len = len;
  memcpy(s_stage.data, data, len);
  s_stage.wait = 1;
  bool ok = false;
  meet_ota_job_t *job = &s_stage;
  if (xQueueSend(s_jobs, &job, pdMS_TO_TICKS(10000)) == pdTRUE &&
      xSemaphoreTake(s_done, pdMS_TO_TICKS(10000)) == pdTRUE) {
    ok = s_job_ok;
  }
  xSemaphoreGive(s_submit);
  return ok;
}

bool meet_ota_write_async(uint32_t offset, const uint8_t *data, uint16_t len) {
  if (data == NULL || len == 0 || len > MEET_FOB_OTA_DATA_MAX ||
      s_submit == NULL) {
    return false;
  }
  if (xSemaphoreTake(s_submit, pdMS_TO_TICKS(2000)) != pdTRUE) {
    return false;
  }
  meet_ota_stage_clear(MEET_OTA_JOB_WRITE);
  s_stage.offset = offset;
  s_stage.len = len;
  memcpy(s_stage.data, data, len);
  s_stage.wait = 0;
  meet_ota_job_t *job = &s_stage;
  if (xQueueSend(s_jobs, &job, 0) != pdTRUE) {
    xSemaphoreGive(s_submit);
    return false;
  }
  return true;
}

bool meet_ota_commit(void) {
  if (s_submit == NULL) {
    return false;
  }
  if (xSemaphoreTake(s_submit, pdMS_TO_TICKS(30000)) != pdTRUE) {
    return false;
  }
  meet_ota_stage_clear(MEET_OTA_JOB_COMMIT);
  s_stage.wait = 1;
  bool ok = false;
  meet_ota_job_t *job = &s_stage;
  if (xQueueSend(s_jobs, &job, pdMS_TO_TICKS(30000)) == pdTRUE &&
      xSemaphoreTake(s_done, pdMS_TO_TICKS(30000)) == pdTRUE) {
    ok = s_job_ok;
  }
  xSemaphoreGive(s_submit);
  return ok;
}

bool meet_ota_commit_async(void) {
  if (s_submit == NULL) {
    return false;
  }
  if (xSemaphoreTake(s_submit, pdMS_TO_TICKS(2000)) != pdTRUE) {
    return false;
  }
  meet_ota_stage_clear(MEET_OTA_JOB_COMMIT);
  s_stage.wait = 0;
  meet_ota_job_t *job = &s_stage;
  if (xQueueSend(s_jobs, &job, 0) != pdTRUE) {
    xSemaphoreGive(s_submit);
    return false;
  }
  return true;
}

void meet_ota_abort(void) {
  s_abort_req = true;
  if (s_submit == NULL) {
    return;
  }
  if (xSemaphoreTake(s_submit, pdMS_TO_TICKS(5000)) != pdTRUE) {
    return;
  }
  meet_ota_stage_clear(MEET_OTA_JOB_ABORT);
  s_stage.wait = 1;
  meet_ota_job_t *job = &s_stage;
  if (xQueueSend(s_jobs, &job, pdMS_TO_TICKS(5000)) == pdTRUE) {
    (void)xSemaphoreTake(s_done, pdMS_TO_TICKS(5000));
  }
  xSemaphoreGive(s_submit);
}

void meet_ota_request_abort(void) {
  s_abort_req = true;
  if (s_submit == NULL) {
    return;
  }
  if (xSemaphoreTake(s_submit, 0) != pdTRUE) {
    return;
  }
  meet_ota_stage_clear(MEET_OTA_JOB_ABORT);
  s_stage.wait = 0;
  meet_ota_job_t *job = &s_stage;
  if (xQueueSend(s_jobs, &job, 0) != pdTRUE) {
    xSemaphoreGive(s_submit);
  }
}
