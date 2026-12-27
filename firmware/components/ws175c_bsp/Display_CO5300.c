/**
 * @file Display_CO5300.c
 * @brief CO5300 AMOLED panel helpers (brightness via command 0x51).
 */

#include "Display_SPD2010.h"

#include "bsp/display.h"
#include "bsp/esp32_s3_touch_amoled_1_75c.h"

#include "esp_log.h"

static const char *TAG = "CO5300";

uint8_t LCD_Backlight = 70;

void Set_Backlight(uint8_t light) {
  if (light > Backlight_MAX) {
    light = Backlight_MAX;
  }
  LCD_Backlight = light;
  const esp_err_t err = bsp_display_brightness_set((int)light);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "brightness set failed: %s", esp_err_to_name(err));
  }
}

void LCD_Init(void) {
  /* Display hardware is initialized by LVGL_Init() via bsp_display_start(). */
  Set_Backlight(LCD_Backlight);
}
