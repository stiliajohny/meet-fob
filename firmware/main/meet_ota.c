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
static esp_ota_handle_t s_handle;
static const esp_partition_t *s_part;
static mbedtls_sha256_context s_sha;
static uint8_t s_expect_sha[MEET_FOB_OTA_SHA_LEN];
static bool s_sha_open;
static bool s_handle_open;

static void meet_ota_publish_locked(void) {
  if (s_status.size > 0) {
    uint32_t pct = (s_status.received * 100u) / s_status.size;
    s_status.percent = (uint8_t)(pct > 100u ? 100u : pct);
  } else {
    s_status.percent = 0;
  }
  if (s_on_event != NULL) {
    s_on_event(&s_status);
  }
}

static void meet_ota_set_locked(uint8_t state, uint8_t err) {
  s_status.state = state;
  s_status.err = err;
  meet_ota_publish_locked();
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
  meet_ota_set_locked(MEET_FOB_OTA_STATE_ERROR, err);
}

static bool meet_ota_do_start(const meet_ota_job_t *job) {
  if (!meet_fob_ota_size_valid(job->size)) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_SIZE);
    return false;
  }
  if (s_handle_open || s_status.state == MEET_FOB_OTA_STATE_READY ||
      s_status.state == MEET_FOB_OTA_STATE_WRITING ||
      s_status.state == MEET_FOB_OTA_STATE_VERIFY) {
    return false;
  }
  meet_ota_close_locked();
  s_part = esp_ota_get_next_update_partition(NULL);
  if (s_part == NULL) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_WRITE);
    return false;
  }
  ESP_LOGI(TAG, "erase %s size=%u", s_part->label, (unsigned)job->size);
  const esp_err_t err = esp_ota_begin(s_part, job->size, &s_handle);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_ota_begin %s", esp_err_to_name(err));
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_WRITE);
    return false;
  }
  s_handle_open = true;
  mbedtls_sha256_init(&s_sha);
  if (mbedtls_sha256_starts(&s_sha, 0) != 0) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_HASH);
    return false;
  }
  s_sha_open = true;
  memcpy(s_expect_sha, job->sha, MEET_FOB_OTA_SHA_LEN);
  s_status.size = job->size;
  s_status.received = 0;
  meet_ota_set_locked(MEET_FOB_OTA_STATE_READY, MEET_FOB_OTA_ERR_NONE);
  return true;
}

static bool meet_ota_do_write(const meet_ota_job_t *job) {
  if (!s_handle_open || (s_status.state != MEET_FOB_OTA_STATE_READY &&
                         s_status.state != MEET_FOB_OTA_STATE_WRITING)) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_STATE);
    return false;
  }
  if (job->len == 0 || job->len > MEET_FOB_OTA_DATA_MAX) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_WRITE);
    return false;
  }
  if (job->offset != s_status.received ||
      (s_status.received + job->len) > s_status.size) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_OFFSET);
    return false;
  }
  if (s_status.received == 0 && job->data[0] != 0xE9u) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_WRITE);
    return false;
  }
  const esp_err_t err = esp_ota_write(s_handle, job->data, job->len);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_ota_write %s", esp_err_to_name(err));
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_WRITE);
    return false;
  }
  if (mbedtls_sha256_update(&s_sha, job->data, job->len) != 0) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_HASH);
    return false;
  }
  s_status.received += job->len;
  meet_ota_set_locked(MEET_FOB_OTA_STATE_WRITING, MEET_FOB_OTA_ERR_NONE);
  return true;
}

static bool meet_ota_do_commit(void) {
  uint8_t digest[MEET_FOB_OTA_SHA_LEN];
  if (!s_handle_open || s_status.received != s_status.size) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_STATE);
    return false;
  }
  meet_ota_set_locked(MEET_FOB_OTA_STATE_VERIFY, MEET_FOB_OTA_ERR_NONE);
  if (mbedtls_sha256_finish(&s_sha, digest) != 0) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_HASH);
    return false;
  }
  mbedtls_sha256_free(&s_sha);
  s_sha_open = false;
  if (memcmp(digest, s_expect_sha, MEET_FOB_OTA_SHA_LEN) != 0) {
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_HASH);
    return false;
  }
  esp_err_t err = esp_ota_end(s_handle);
  s_handle_open = false;
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_ota_end %s", esp_err_to_name(err));
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_COMMIT);
    return false;
  }
  err = esp_ota_set_boot_partition(s_part);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "set boot %s", esp_err_to_name(err));
    meet_ota_fail_locked(MEET_FOB_OTA_ERR_COMMIT);
    return false;
  }
  meet_ota_set_locked(MEET_FOB_OTA_STATE_REBOOT, MEET_FOB_OTA_ERR_NONE);
  ESP_LOGI(TAG, "OTA complete, rebooting");
  vTaskDelay(pdMS_TO_TICKS(400));
  esp_restart();
  return true;
}

static void meet_ota_do_abort(void) {
  meet_ota_close_locked();
  s_status.received = 0;
  s_status.size = 0;
  meet_ota_set_locked(MEET_FOB_OTA_STATE_IDLE, MEET_FOB_OTA_ERR_NONE);
}

static void meet_ota_task(void *arg) {
  (void)arg;
  meet_ota_job_t job;
  for (;;) {
    if (xQueueReceive(s_jobs, &job, portMAX_DELAY) != pdTRUE) {
      continue;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    switch (job.op) {
    case MEET_OTA_JOB_START:
      s_job_ok = meet_ota_do_start(&job);
      break;
    case MEET_OTA_JOB_WRITE:
      s_job_ok = meet_ota_do_write(&job);
      break;
    case MEET_OTA_JOB_COMMIT:
      s_job_ok = meet_ota_do_commit();
      break;
    case MEET_OTA_JOB_ABORT:
      meet_ota_do_abort();
      s_job_ok = true;
      break;
    default:
      s_job_ok = false;
      break;
    }
    xSemaphoreGive(s_lock);
    if (job.wait) {
      xSemaphoreGive(s_done);
    } else if (s_submit != NULL) {
      xSemaphoreGive(s_submit);
    }
  }
}

static bool meet_ota_submit(meet_ota_job_t *job, TickType_t wait) {
  if (s_jobs == NULL || s_submit == NULL || job == NULL) {
    return false;
  }
  if (xSemaphoreTake(s_submit, wait) != pdTRUE) {
    return false;
  }
  bool ok = false;
  if (xQueueSend(s_jobs, job, wait) == pdTRUE &&
      xSemaphoreTake(s_done, wait) == pdTRUE) {
    ok = s_job_ok;
  }
  xSemaphoreGive(s_submit);
  return ok;
}

void meet_ota_init(meet_ota_event_cb_t on_event) {
  s_on_event = on_event;
  memset(&s_status, 0, sizeof(s_status));
  s_lock = xSemaphoreCreateMutex();
  s_submit = xSemaphoreCreateMutex();
  s_done = xSemaphoreCreateBinary();
  s_jobs = xQueueCreate(1, sizeof(meet_ota_job_t));
  const BaseType_t ok =
      xTaskCreatePinnedToCore(meet_ota_task, "meet_ota", 8192, NULL, 6, NULL, 0);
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
  return s_status.state == MEET_FOB_OTA_STATE_READY ||
         s_status.state == MEET_FOB_OTA_STATE_WRITING ||
         s_status.state == MEET_FOB_OTA_STATE_VERIFY ||
         s_status.state == MEET_FOB_OTA_STATE_REBOOT;
}

void meet_ota_get_status(meet_fob_ota_status_t *status) {
  if (status == NULL) {
    return;
  }
  if (s_lock != NULL) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
  }
  *status = s_status;
  if (s_lock != NULL) {
    xSemaphoreGive(s_lock);
  }
}

bool meet_ota_start(uint32_t size, const uint8_t sha256[MEET_FOB_OTA_SHA_LEN]) {
  if (sha256 == NULL || !meet_fob_ota_size_valid(size)) {
    return false;
  }
  meet_ota_job_t job;
  memset(&job, 0, sizeof(job));
  job.op = MEET_OTA_JOB_START;
  job.wait = 1;
  job.size = size;
  memcpy(job.sha, sha256, MEET_FOB_OTA_SHA_LEN);
  return meet_ota_submit(&job, pdMS_TO_TICKS(60000));
}

bool meet_ota_start_async(uint32_t size,
                          const uint8_t sha256[MEET_FOB_OTA_SHA_LEN]) {
  if (sha256 == NULL || !meet_fob_ota_size_valid(size) || s_jobs == NULL ||
      s_submit == NULL) {
    return false;
  }
  if (xSemaphoreTake(s_submit, 0) != pdTRUE) {
    return false;
  }
  meet_ota_job_t job;
  memset(&job, 0, sizeof(job));
  job.op = MEET_OTA_JOB_START;
  job.wait = 0;
  job.size = size;
  memcpy(job.sha, sha256, MEET_FOB_OTA_SHA_LEN);
  if (xQueueSend(s_jobs, &job, 0) != pdTRUE) {
    xSemaphoreGive(s_submit);
    return false;
  }
  return true;
}

bool meet_ota_write(uint32_t offset, const uint8_t *data, uint16_t len) {
  if (data == NULL || len == 0 || len > MEET_FOB_OTA_DATA_MAX) {
    return false;
  }
  meet_ota_job_t job;
  memset(&job, 0, sizeof(job));
  job.op = MEET_OTA_JOB_WRITE;
  job.wait = 1;
  job.offset = offset;
  job.len = len;
  memcpy(job.data, data, len);
  return meet_ota_submit(&job, pdMS_TO_TICKS(10000));
}

bool meet_ota_commit(void) {
  meet_ota_job_t job;
  memset(&job, 0, sizeof(job));
  job.op = MEET_OTA_JOB_COMMIT;
  job.wait = 1;
  return meet_ota_submit(&job, pdMS_TO_TICKS(30000));
}

void meet_ota_abort(void) {
  meet_ota_job_t job;
  memset(&job, 0, sizeof(job));
  job.op = MEET_OTA_JOB_ABORT;
  job.wait = 1;
  (void)meet_ota_submit(&job, pdMS_TO_TICKS(5000));
}
