#include "graphics_port.h"
#include "graphics_lifecycle.h"
#include "waveshare_rgb_lcd_port.h"
#include "esp_lv_adapter.h"
#include "esp_log.h"

static graphics_status_t state=GRAPHICS_NOT_STARTED;
static bool init(void *context)
{
    (void)context;
    const esp_lv_adapter_rotation_t rotation=ESP_LV_ADAPTER_ROTATE_0;
    const esp_lv_adapter_tear_avoid_mode_t tear_mode=ESP_LV_ADAPTER_TEAR_AVOID_MODE_DEFAULT_RGB;
    esp_lcd_panel_handle_t panel=NULL;
    esp_lcd_touch_handle_t touch=NULL;
    if(waveshare_esp32_s3_rgb_lcd_init(tear_mode,rotation,&panel,&touch)!=ESP_OK)return false;
    esp_lv_adapter_config_t config=ESP_LV_ADAPTER_DEFAULT_CONFIG();
    config.task_stack_size=12*1024;
    config.stack_in_psram=true;
    if(esp_lv_adapter_init(&config)!=ESP_OK)return false;
    esp_lv_adapter_display_config_t display_config=ESP_LV_ADAPTER_DISPLAY_RGB_DEFAULT_CONFIG(
        panel,NULL,EXAMPLE_LCD_H_RES,EXAMPLE_LCD_V_RES,rotation);
    display_config.profile.use_psram=true;
    lv_display_t *display=esp_lv_adapter_register_display(&display_config);
    if(!display)return false;
    esp_lv_adapter_touch_config_t touch_config=ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(display,touch);
    if(!esp_lv_adapter_register_touch(&touch_config))return false;
    return esp_lv_adapter_start()==ESP_OK;
}
static bool lock(void *context){(void)context;return esp_lv_adapter_lock(-1)==ESP_OK;}
static void unlock(void *context){(void)context;esp_lv_adapter_unlock();}
static bool backlight(void *context){(void)context;return waveshare_rgb_lcd_backlight_on()==ESP_OK;}
graphics_status_t graphics_start(graphics_create_fn create,void *context)
{
    static const graphics_backend_t backend={NULL,init,lock,unlock,backlight};
    return graphics_lifecycle_start(&state,&backend,create,context);
}
