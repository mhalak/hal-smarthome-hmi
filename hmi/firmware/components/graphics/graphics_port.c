#include "graphics_port.h"
#include "graphics_lifecycle.h"
#include "waveshare_rgb_lcd_port.h"
#include "hmi_startup_trace.h"
#include "esp_lv_adapter.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "graphics_perf.h"
#include "sdkconfig.h"

static const char *TAG="graphics";
/* Display buffering (#96). Triple partial copies almost the whole frame between
 * PSRAM framebuffers after every refresh; double direct syncs only the redrawn
 * areas and waits for the panel's vertical sync. */
#if CONFIG_HMI_DISPLAY_BUFFERING_DOUBLE_DIRECT
#define HMI_TEAR_MODE ESP_LV_ADAPTER_TEAR_AVOID_MODE_DOUBLE_DIRECT
#else
#define HMI_TEAR_MODE ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL
#endif
static graphics_status_t state=GRAPHICS_NOT_STARTED;
/* Display statistics. Written only from the LVGL refresh callbacks (render thread);
 * the spinlock covers the short copies, never any rendering. */
static graphics_perf_t perf;
static portMUX_TYPE perf_lock=portMUX_INITIALIZER_UNLOCKED;
static volatile bool perf_active;
static uint64_t refresh_start_us;
static bool refresh_rendered;
#if CONFIG_HMI_LIVE_SCAN_TRIAL
#include "driver/pulse_cnt.h"
#include "live_scans.h"
static pcnt_unit_handle_t vsync_counter;
static live_scans_t scans;
static uint64_t last_report;

/* IDF 5.5 appends input routing to the panel's existing VSYNC output.
 * No driver callback is replaced. This counter lives for the whole boot. */
static bool start_counter(void)
{
    const pcnt_unit_config_t unit={.low_limit=-1,.high_limit=LIVE_SCAN_LIMIT};
    const pcnt_chan_config_t input={.edge_gpio_num=EXAMPLE_LCD_IO_RGB_VSYNC,.level_gpio_num=-1};
    pcnt_channel_handle_t channel=NULL;
    if(pcnt_new_unit(&unit,&vsync_counter)!=ESP_OK)return false;
    if(pcnt_new_channel(vsync_counter,&input,&channel)!=ESP_OK)goto fail;
    if(pcnt_channel_set_edge_action(channel,PCNT_CHANNEL_EDGE_ACTION_INCREASE,
                                   PCNT_CHANNEL_EDGE_ACTION_HOLD)!=ESP_OK)goto fail;
    if(pcnt_unit_enable(vsync_counter)!=ESP_OK)goto fail;
    if(pcnt_unit_start(vsync_counter)==ESP_OK)return true;
    pcnt_unit_disable(vsync_counter);
fail:
    if(channel)pcnt_del_channel(channel);
    pcnt_del_unit(vsync_counter);
    vsync_counter=NULL;
    return false;
}
#endif
static void refresh_event(lv_event_t *e)
{
    const uint64_t now=(uint64_t)esp_timer_get_time();
    switch(lv_event_get_code(e)){
    /* Public LVGL display events only; the adapter's driver callbacks are not replaced. The
     * bookkeeping is a few stores under the same short spinlock; whether the adapter delivers each
     * event is unverified on hardware, and an unobserved span is reported as unavailable. */
    case LV_EVENT_RENDER_READY:
        portENTER_CRITICAL(&perf_lock);
        graphics_perf_span_end(&perf,GRAPHICS_SPAN_RENDER,now);
        portEXIT_CRITICAL(&perf_lock);
        break;
    case LV_EVENT_FLUSH_START:
        portENTER_CRITICAL(&perf_lock);
        graphics_perf_span_begin(&perf,GRAPHICS_SPAN_FLUSH,now);
        portEXIT_CRITICAL(&perf_lock);
        break;
    case LV_EVENT_FLUSH_FINISH:
        portENTER_CRITICAL(&perf_lock);
        graphics_perf_span_end(&perf,GRAPHICS_SPAN_FLUSH,now);
        portEXIT_CRITICAL(&perf_lock);
        break;
    case LV_EVENT_FLUSH_WAIT_START:
        portENTER_CRITICAL(&perf_lock);
        graphics_perf_span_begin(&perf,GRAPHICS_SPAN_WAIT,now);
        portEXIT_CRITICAL(&perf_lock);
        break;
    case LV_EVENT_FLUSH_WAIT_FINISH:
        portENTER_CRITICAL(&perf_lock);
        graphics_perf_span_end(&perf,GRAPHICS_SPAN_WAIT,now);
        portEXIT_CRITICAL(&perf_lock);
        break;
    case LV_EVENT_REFR_START:refresh_start_us=now;refresh_rendered=false;break;
    /* A refresh cycle with nothing dirty renders nothing and is not a frame. */
    case LV_EVENT_RENDER_START:
        refresh_rendered=true;
        portENTER_CRITICAL(&perf_lock);
        graphics_perf_span_begin(&perf,GRAPHICS_SPAN_RENDER,now);
        portEXIT_CRITICAL(&perf_lock);
        break;
    case LV_EVENT_REFR_READY:{
        if(!refresh_rendered)break;
        refresh_rendered=false;
        const uint64_t span=now>=refresh_start_us?now-refresh_start_us:0;
        const uint32_t render_us=span>UINT32_MAX?UINT32_MAX:(uint32_t)span;
#if CONFIG_HMI_LIVE_SCAN_TRIAL
        int count=-1;
        if(!vsync_counter||pcnt_unit_get_count(vsync_counter,&count)!=ESP_OK)count=-1;
#endif
        portENTER_CRITICAL(&perf_lock);
#if CONFIG_HMI_LIVE_SCAN_TRIAL
        live_sample(&scans,now,count);
#endif
        graphics_perf_frame(&perf,now,render_us);
        portEXIT_CRITICAL(&perf_lock);
        break;
    }
    default:break;
    }
}
bool graphics_perf_read(graphics_perf_snapshot_t *out)
{
    if(!out||!perf_active)return false;
    const uint64_t now=(uint64_t)esp_timer_get_time();
    portENTER_CRITICAL(&perf_lock);
    graphics_perf_snapshot(&perf,now,out);
#if CONFIG_HMI_LIVE_SCAN_TRIAL
    live_scans_t window={0};
    const bool report=now>last_report && now-last_report>=10000000u;
    if(report){
        last_report=now;
        window=scans;
        scans=(live_scans_t){.valid=window.valid,.last_count=window.last_count,.last_us=window.last_us};
    }
#endif
    portEXIT_CRITICAL(&perf_lock);
#if CONFIG_HMI_LIVE_SCAN_TRIAL
    if(report){
        ESP_LOGI(TAG,"HMI_SCAN t_us=%llu n=%lu edges=%lu gaps=%lu same=%lu max_us=%lu lost=%lu",
                 (unsigned long long)now,(unsigned long)window.n,(unsigned long)window.edges,
                 (unsigned long)window.gaps,(unsigned long)window.same,
                 (unsigned long)window.max_us,(unsigned long)window.lost);
    }
#endif
    return true;
}
bool graphics_perf_spans_read(graphics_perf_span_t out[GRAPHICS_SPAN_COUNT])
{
    if(!out||!perf_active)return false;
    portENTER_CRITICAL(&perf_lock);
    graphics_perf_spans(&perf,out);
    portEXIT_CRITICAL(&perf_lock);
    return true;
}
bool graphics_perf_interval_read(graphics_perf_interval_t *window,graphics_perf_interval_t *total)
{
    if(!perf_active)return false;
    const uint64_t now=(uint64_t)esp_timer_get_time();
    portENTER_CRITICAL(&perf_lock);
    graphics_perf_interval_snapshot(&perf,now,window,total);
    portEXIT_CRITICAL(&perf_lock);
    return true;
}
static bool init(void *context)
{
    (void)context;
    const esp_lv_adapter_rotation_t rotation=ESP_LV_ADAPTER_ROTATE_0;
    const esp_lv_adapter_tear_avoid_mode_t tear_mode=HMI_TEAR_MODE;
    esp_lcd_panel_handle_t panel=NULL;
    esp_lcd_touch_handle_t touch=NULL;
    hmi_startup_trace(HMI_TRACE_GFX_LCD_INIT);
    ESP_LOGI(TAG,"Initialize LCD and touch");
    esp_err_t result=waveshare_esp32_s3_rgb_lcd_init(tear_mode,rotation,&panel,&touch);
    if(result!=ESP_OK){
        ESP_LOGE(TAG,"LCD/touch initialization failed: %s",esp_err_to_name(result));
        return false;
    }
    hmi_startup_trace(HMI_TRACE_GFX_LCD_READY);
    ESP_LOGI(TAG,"LCD and touch initialized");
    esp_lv_adapter_config_t config=ESP_LV_ADAPTER_DEFAULT_CONFIG();
    config.task_stack_size=12*1024;
#if CONFIG_HMI_LIVE_TELEMETRY_ONLY
    /* Communication Settings commits NVS on the LVGL task. Flash writes
     * disable the PSRAM cache, so that task needs an internal stack. */
    config.stack_in_psram=false;
#else
    config.stack_in_psram=true;
#endif
    hmi_startup_trace(HMI_TRACE_GFX_ADAPTER_INIT);
    ESP_LOGI(TAG,"Initialize LVGL adapter");
    result=esp_lv_adapter_init(&config);
    if(result!=ESP_OK){
        ESP_LOGE(TAG,"LVGL adapter initialization failed: %s",esp_err_to_name(result));
        return false;
    }
    hmi_startup_trace(HMI_TRACE_GFX_ADAPTER_READY);
    ESP_LOGI(TAG,"LVGL adapter initialized");
    esp_lv_adapter_display_config_t display_config=ESP_LV_ADAPTER_DISPLAY_RGB_DEFAULT_CONFIG(
        panel,NULL,EXAMPLE_LCD_H_RES,EXAMPLE_LCD_V_RES,rotation);
    /* The panel was created with the framebuffer count of this mode. */
    display_config.tear_avoid_mode=tear_mode;
    display_config.profile.use_psram=true;
    hmi_startup_trace(HMI_TRACE_GFX_DISPLAY_REGISTER);
    ESP_LOGI(TAG,"Register LVGL display");
#if CONFIG_HMI_LIVE_TELEMETRY_ONLY && CONFIG_LCD_RGB_ISR_IRAM_SAFE
    /* The adapter allocates its RGB callback context with calloc. The IRAM-safe
     * driver requires internal RAM for that context. Framebuffers still use
     * the explicit PSRAM capabilities in the display profile. */
    heap_caps_malloc_extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL);
#endif
    lv_display_t *display=esp_lv_adapter_register_display(&display_config);
#if CONFIG_HMI_LIVE_TELEMETRY_ONLY && CONFIG_LCD_RGB_ISR_IRAM_SAFE
    heap_caps_malloc_extmem_enable(0);
#endif
    if(!display){ESP_LOGE(TAG,"LVGL display registration failed");return false;}
    /* Registered before the adapter task starts, so no event can race the setup. */
#if CONFIG_HMI_LIVE_SCAN_TRIAL
    lv_timer_t *refresh=lv_display_get_refr_timer(display);
    if(!refresh){ESP_LOGE(TAG,"Missing display timer");return false;}
    lv_timer_set_period(refresh,5);
    const bool counting=start_counter();
    ESP_LOGI(TAG,"HMI_SCAN target=45 refresh_requested_ms=5 pcnt=%s",
             counting?"ready":"unavailable");
#endif
    graphics_perf_reset(&perf);
    lv_display_add_event_cb(display,refresh_event,LV_EVENT_REFR_START,NULL);
    lv_display_add_event_cb(display,refresh_event,LV_EVENT_RENDER_START,NULL);
    lv_display_add_event_cb(display,refresh_event,LV_EVENT_REFR_READY,NULL);
    lv_display_add_event_cb(display,refresh_event,LV_EVENT_RENDER_READY,NULL);
    lv_display_add_event_cb(display,refresh_event,LV_EVENT_FLUSH_START,NULL);
    lv_display_add_event_cb(display,refresh_event,LV_EVENT_FLUSH_FINISH,NULL);
    lv_display_add_event_cb(display,refresh_event,LV_EVENT_FLUSH_WAIT_START,NULL);
    lv_display_add_event_cb(display,refresh_event,LV_EVENT_FLUSH_WAIT_FINISH,NULL);
    perf_active=true;
    hmi_startup_trace(HMI_TRACE_GFX_DISPLAY_READY);
    ESP_LOGI(TAG,"LVGL display registered");
    esp_lv_adapter_touch_config_t touch_config=ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(display,touch);
    hmi_startup_trace(HMI_TRACE_GFX_TOUCH_REGISTER);
    ESP_LOGI(TAG,"Register LVGL touch");
    if(!esp_lv_adapter_register_touch(&touch_config)){
        ESP_LOGE(TAG,"LVGL touch registration failed");
        return false;
    }
    hmi_startup_trace(HMI_TRACE_GFX_ADAPTER_START);
    ESP_LOGI(TAG,"Start LVGL adapter task");
    result=esp_lv_adapter_start();
    if(result!=ESP_OK){
        ESP_LOGE(TAG,"LVGL adapter start failed: %s",esp_err_to_name(result));
        return false;
    }
    hmi_startup_trace(HMI_TRACE_GFX_ADAPTER_STARTED);
    ESP_LOGI(TAG,"LVGL adapter task started");
    return true;
}
static bool lock(void *context)
{
    (void)context;
    hmi_startup_trace(HMI_TRACE_GFX_LOCK_ACQUIRE);
    ESP_LOGI(TAG,"Acquire startup LVGL lock");
    const esp_err_t result=esp_lv_adapter_lock(-1);
    if(result!=ESP_OK){ESP_LOGE(TAG,"LVGL lock failed: %s",esp_err_to_name(result));return false;}
    hmi_startup_trace(HMI_TRACE_GFX_LOCK_ACQUIRED);
    ESP_LOGI(TAG,"Startup LVGL lock acquired");
    return true;
}
static void unlock(void *context){(void)context;esp_lv_adapter_unlock();}
static bool backlight(void *context)
{
    (void)context;
    hmi_startup_trace(HMI_TRACE_GFX_BACKLIGHT_ENABLE);
    ESP_LOGI(TAG,"Enable LCD backlight");
    const esp_err_t result=waveshare_rgb_lcd_backlight_on();
    if(result!=ESP_OK){ESP_LOGE(TAG,"Backlight enable failed: %s",esp_err_to_name(result));return false;}
    hmi_startup_trace(HMI_TRACE_GFX_BACKLIGHT_ENABLED);
    ESP_LOGI(TAG,"LCD backlight enabled");
    return true;
}
graphics_status_t graphics_start(graphics_create_fn create,void *context)
{
    static const graphics_backend_t backend={NULL,init,lock,unlock,backlight};
    return graphics_lifecycle_start(&state,&backend,create,context);
}
