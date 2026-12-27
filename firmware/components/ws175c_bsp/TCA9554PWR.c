/**
 * @file TCA9554PWR.c
 * @brief No-op stubs: the 1.75C board has no I/O expander or TF slot.
 */

#include "TCA9554PWR.h"

#include "esp_err.h"

esp_err_t EXIO_Init(void) { return ESP_OK; }

void Set_EXIO(uint8_t pin, bool state) {
  (void)pin;
  (void)state;
}

uint8_t Read_REG(uint8_t reg) {
  (void)reg;
  return 0U;
}

void Write_REG(uint8_t reg, uint8_t val) {
  (void)reg;
  (void)val;
}

void Mode_EXIO(uint8_t pin, uint8_t state) {
  (void)pin;
  (void)state;
}
