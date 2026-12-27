#pragma once

#include "esp_err.h"

esp_err_t BAT_Init(void);
esp_err_t BAT_Read_Millivolts(int *out_mv);
