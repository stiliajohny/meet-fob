/**
 * @file meet_cdc_ota.h
 * @brief USB CDC framing for the shared OTA writer.
 */
#pragma once

#include "meet_fob_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Start the CDC OTA reader task. */
void meet_cdc_ota_start(void);

/** Send the latest OTA status on CDC when a USB host is listening. */
void meet_cdc_ota_publish(const meet_fob_ota_status_t *status);

#ifdef __cplusplus
}
#endif
