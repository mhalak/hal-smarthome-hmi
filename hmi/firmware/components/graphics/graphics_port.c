#include "graphics_port.h"
#include "graphics_lifecycle.h"
#include "waveshare_rgb_lcd_port.h"
#include "esp_lv_adapter.h"
#include "esp_log.h"

static const char *TAG="graphics";
static graphics_status_t state=GRAPHICS_NOT_STARTED;
static bool init(void *context)
{
    (void)context;
    const esp_lv_adapter_rotation_t rotation=ESP_LV_ADAPTER_ROTATE_0;
    const esp_lv_adapter_tear_avoid_mode_t tear_mode=ESP_LV_ADAPTER_TEAR_AVOID_MODE_DEFAULT_RGB;
    esp_lcd_panel_handle_t panel=NULL;
    esp_lcd_touch_handle_t touch=NULL;
    ESP_LOGI(TAG,"Initialize LCD and touch");
    esp_err_t result=waveshare_esp32_s3_rgb_lcd_init(tear_mode,rotation,&panel,&touch);
    if(result!=ESP_OK){
        ESP_LOGE(TAG,"LCD/touch initialization failed: %s",esp_err_to_name(result));
        return false;
    }
    ESP_LOGI(TAG,"LCD and touch initialized");
    esp_lv_adapter_config_t config=ESP_LV_ADAPTER_DEFAULT_CONFIG();
    config.task_stack_size=12*1024;
    config.stack_in_psram=true;
    ESP_LOGI(TAG,"Initialize LVGL adapter");
    result=esp_lv_adapter_init(&config);
    if(result!=ESP_OK){
        ESP_LOGE(TAG,"LVGL adapter initialization failed: %s",esp_err_to_name(result));
        return false;
    }
    ESP_LOGI(TAG,"LVGL adapter initialized");
    esp_lv_adapter_display_config_t display_config=ESP_LV_ADAPTER_DISPLAY_RGB_DEFAULT_CONFIG(
        panel,NULL,EXAMPLE_LCD_H_RES,EXAMPLE_LCD_V_RES,rotation);
    display_config.profile.use_psram=true;
    ESP_LOGI(TAG,"Register LVGL display");
    lv_display_t *display=esp_lv_adapter_register_display(&display_config);
    if(!display){ESP_LOGE(TAG,"LVGL display registration failed");return false;}
    ESP_LOGI(TAG,"LVGL display registered");
    esp_lv_adapter_touch_config_t touch_config=ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(display,touch);
    ESP_LOGI(TAG,"Register LVGL touch");
    if(!esp_lv_adapter_register_touch(&touch_config)){
        ESP_LOGE(TAG,"LVGL touch registration failed");
        return false;
    }
    ESP_LOGI(TAG,"Start LVGL adapter task");
    result=esp_lv_adapter_start();
    if(result!=ESP_OK){
        ESP_LOGE(TAG,"LVGL adapter start failed: %s",esp_err_to_name(result));
        return false;
    }
    ESP_LOGI(TAG,"LVGL adapter task started");
    return true;
}
static bool lock(void *context)
{
    (void)context;
    ESP_LOGI(TAG,"Acquire startup LVGL lock");
    const esp_err_t result=esp_lv_adapter_lock(-1);
    if(result!=ESP_OK){ESP_LOGE(TAG,"LVGL lock failed: %s",esp_err_to_name(result));return false;}
    ESP_LOGI(TAG,"Startup LVGL lock acquired");
    return true;
}
static void unlock(void *context){(void)context;esp_lv_adapter_unlock();}
static bool backlight(void *context)
{
    (void)context;
    ESP_LOGI(TAG,"Enable LCD backlight");
    const esp_err_t result=waveshare_rgb_lcd_backlight_on();
    if(result!=ESP_OK){ESP_LOGE(TAG,"Backlight enable failed: %s",esp_err_to_name(result));return false;}
    ESP_LOGI(TAG,"LCD backlight enabled");
    return true;
}
graphics_status_t graphics_start(graphics_create_fn create,void *context)
{
    static const graphics_backend_t backend={NULL,init,lock,unlock,backlight};
    return graphics_lifecycle_start(&state,&backend,create,context);
}
