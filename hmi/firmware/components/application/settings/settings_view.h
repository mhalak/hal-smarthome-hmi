#pragma once
#include "hmi_settings_model.h"

/* GUI task only. Return the startup values and notify the owner on successful Apply. */
typedef void (*settings_committed_fn)(hmi_settings_t value);
hmi_settings_t settings_view_create(settings_committed_fn committed);
void settings_view_open(const char *page_name, bool show_energy);
bool settings_view_is_open(void);
void settings_view_dismiss(void);
