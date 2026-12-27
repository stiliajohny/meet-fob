/**
 * @file meet_ota.h
 * @brief Shared OTA slot writer for BLE and USB CDC firmware updates.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "meet_fob_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*meet_ota_event_cb_t)(const meet_fob_ota_status_t *status);

/** Start the OTA worker and idle status. */
void meet_ota_init(meet_ota_event_cb_t on_event);

/** Mark this boot successful so rollback stays on the new image. */
void meet_ota_confirm_boot(void);

/** True while an OTA write or verify is in progress. */
bool meet_ota_active(void);

/** Copy the latest OTA status snapshot. */
void meet_ota_get_status(meet_fob_ota_status_t *status);

/**
 * Queue erase of the inactive slot. Returns false if busy or size is invalid.
 * Status becomes READY after the slot is erased.
 */
bool meet_ota_start(uint32_t size, const uint8_t sha256[MEET_FOB_OTA_SHA_LEN]);

/** Queue slot erase and return immediately. Status notifies READY or ERROR. */
bool meet_ota_start_async(uint32_t size,
                          const uint8_t sha256[MEET_FOB_OTA_SHA_LEN]);

/** Write the next sequential image bytes. */
bool meet_ota_write(uint32_t offset, const uint8_t *data, uint16_t len);

/** Queue the next image bytes and return immediately. */
bool meet_ota_write_async(uint32_t offset, const uint8_t *data, uint16_t len);

/** Verify SHA-256, set the boot slot, and reboot. */
bool meet_ota_commit(void);

/** Queue verify-and-reboot and return immediately. */
bool meet_ota_commit_async(void);

/** Drop an in-progress update and return to idle. */
void meet_ota_abort(void);

/** Ask the worker to abort without blocking the caller. */
void meet_ota_request_abort(void);

#ifdef __cplusplus
}
#endif
