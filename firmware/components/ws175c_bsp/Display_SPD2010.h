#pragma once

/**
 * @file Display_SPD2010.h
 * @brief Compatibility header: maps the 1.46" API onto the 1.75C CO5300 panel.
 */

#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"

#define EXAMPLE_LCD_WIDTH (466)
#define EXAMPLE_LCD_HEIGHT (466)
#define EXAMPLE_LCD_COLOR_BITS (16)

#define Backlight_MAX 100

extern esp_lcd_panel_handle_t panel_handle;
extern esp_lcd_panel_io_handle_t panel_io_handle;
extern uint8_t LCD_Backlight;

void LCD_Init(void);
void Set_Backlight(uint8_t light);
