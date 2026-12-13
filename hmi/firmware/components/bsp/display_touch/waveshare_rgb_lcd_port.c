/*
 * SPDX-FileCopyrightText: 2022 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: CC0-1.0
 */

#include "sdkconfig.h"
#include "waveshare_rgb_lcd_port.h"
#include "hmi_startup_trace.h"

#include "esp_lcd_panel_io.h"
#include "esp_lcd_touch_gt911.h"
#include "esp_log.h"
#include "esp_rom_sys.h"

#if CONFIG_HMI_STATIC_RGB_PROBE
#include "../private/rgb_probe_pattern.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR || CONFIG_HMI_COMM_ENABLE
#error "RGB probe must be isolated"
#endif
_Static_assert(EXAMPLE_LCD_H_RES==800 && EXAMPLE_LCD_V_RES==480 &&
               EXAMPLE_RGB_BIT_PER_PIXEL==16,"Check test image geometry");
_Static_assert(CONFIG_HMI_STATIC_RGB_ROWS==10 || CONFIG_HMI_STATIC_RGB_ROWS==20 ||
               CONFIG_HMI_STATIC_RGB_ROWS==30,"Use a whole-frame divisor");
_Static_assert(EXAMPLE_RGB_BOUNCE_BUFFER_SIZE==20*EXAMPLE_LCD_H_RES,
               "Recheck the baseline before comparing different buffers");
#define PROBE_PIXELS (EXAMPLE_LCD_H_RES * CONFIG_HMI_STATIC_RGB_ROWS)

/* A single interrupt writer and a task reading one aligned word. */
static DRAM_ATTR volatile uint32_t vsync_count;
static bool IRAM_ATTR probe_vsync(esp_lcd_panel_handle_t panel,
                                  const esp_lcd_rgb_panel_event_data_t *event,void *ctx)
{
    (void)panel;
    (void)event;
    (void)ctx;
    vsync_count++;
    return false;
}
#endif

static const char *TAG = "lcd_port";
static bool s_i2c_ready = false;

#if CONFIG_EXAMPLE_LCD_TOUCH_CONTROLLER_GT911
static esp_err_t i2c_master_init_if_needed(void)
{
    if (s_i2c_ready) {
        return ESP_OK;
    }

    const i2c_config_t i2c_conf = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = I2C_MASTER_SDA_IO,
        .scl_io_num = I2C_MASTER_SCL_IO,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = I2C_MASTER_FREQ_HZ,
    };

    esp_err_t ret = i2c_param_config(I2C_MASTER_NUM, &i2c_conf);
    if (ret != ESP_OK) {
        return ret;
    }

    ret = i2c_driver_install(I2C_MASTER_NUM, i2c_conf.mode, 0, 0, 0);
    if (ret == ESP_OK || ret == ESP_ERR_INVALID_STATE) {
        s_i2c_ready = true;
        return ESP_OK;
    }

    return ret;
}

static esp_err_t touch_reset_gpio_init(void)
{
    const gpio_config_t io_conf = {
        .pin_bit_mask = GPIO_INPUT_PIN_SEL,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    return gpio_config(&io_conf);
}

static esp_err_t ch422g_init_for_output(void)
{
    uint8_t write_buf = 0x01;
    return i2c_master_write_to_device(I2C_MASTER_NUM, 0x24, &write_buf, 1, I2C_MASTER_TIMEOUT_MS / portTICK_PERIOD_MS);
}

static esp_err_t waveshare_esp32_s3_touch_reset(void)
{
    uint8_t write_buf = 0x2C;

    hmi_startup_trace(HMI_TRACE_BSP_TOUCH_RESET_CH422G);
    ESP_LOGI(TAG, "Touch reset: configure CH422G output");
    ESP_ERROR_CHECK(ch422g_init_for_output());
    hmi_startup_trace(HMI_TRACE_BSP_TOUCH_RESET_GPIO);
    ESP_LOGI(TAG, "Touch reset: configure reset GPIO");
    ESP_ERROR_CHECK(touch_reset_gpio_init());
    hmi_startup_trace(HMI_TRACE_BSP_TOUCH_RESET_ASSERT);
    ESP_LOGI(TAG, "Touch reset: assert reset (USB routing may change)");
    ESP_ERROR_CHECK(i2c_master_write_to_device(I2C_MASTER_NUM, 0x38, &write_buf, 1, I2C_MASTER_TIMEOUT_MS / portTICK_PERIOD_MS));
    ESP_LOGI(TAG, "Touch reset: asserted");
    esp_rom_delay_us(100 * 1000);
    gpio_set_level(EXAMPLE_TOUCH_RESET_GPIO, 0);
    esp_rom_delay_us(100 * 1000);
    hmi_startup_trace(HMI_TRACE_BSP_TOUCH_RESET_RELEASE);
    ESP_LOGI(TAG, "Touch reset: release reset");
    write_buf = 0x2E;
    ESP_ERROR_CHECK(i2c_master_write_to_device(I2C_MASTER_NUM, 0x38, &write_buf, 1, I2C_MASTER_TIMEOUT_MS / portTICK_PERIOD_MS));
    esp_rom_delay_us(200 * 1000);
    hmi_startup_trace(HMI_TRACE_BSP_TOUCH_RESET_COMPLETE);
    ESP_LOGI(TAG, "Touch reset: complete");
    return ESP_OK;
}

#endif

esp_err_t waveshare_rgb_lcd_backlight_on(void)
{
    uint8_t write_buf = 0x1E;

    hmi_startup_trace(HMI_TRACE_BSP_BACKLIGHT_ENABLE);
    ESP_ERROR_CHECK(i2c_master_init_if_needed());
    ESP_ERROR_CHECK(ch422g_init_for_output());
    return i2c_master_write_to_device(I2C_MASTER_NUM, 0x38, &write_buf, 1, I2C_MASTER_TIMEOUT_MS / portTICK_PERIOD_MS);
}

esp_err_t waveshare_esp32_s3_rgb_lcd_init(esp_lv_adapter_tear_avoid_mode_t tear_mode,
                                          esp_lv_adapter_rotation_t rotation,
                                          esp_lcd_panel_handle_t *panel_handle,
                                          esp_lcd_touch_handle_t *touch_handle)
{
    if ((panel_handle == NULL) || (touch_handle == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }

    *panel_handle = NULL;
    *touch_handle = NULL;

#if CONFIG_HMI_STATIC_RGB_PROBE
    (void)tear_mode;
    (void)rotation;
    const uint8_t num_fbs = 2;
#else
    const uint8_t num_fbs = esp_lv_adapter_get_required_frame_buffer_count(tear_mode, rotation);
#endif

    hmi_startup_trace(HMI_TRACE_BSP_PANEL_DRIVER_INSTALL);
    ESP_LOGI(TAG, "Install RGB LCD panel driver");
    esp_lcd_rgb_panel_config_t panel_config = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .timings =  {
            .pclk_hz = EXAMPLE_LCD_PIXEL_CLOCK_HZ,
            .h_res = EXAMPLE_LCD_H_RES,
            .v_res = EXAMPLE_LCD_V_RES,
            .hsync_pulse_width = 4,
            .hsync_back_porch = 8,
            .hsync_front_porch = 8,
            .vsync_pulse_width = 4,
            .vsync_back_porch = 8,
            .vsync_front_porch = 8,
            .flags = {
                .pclk_active_neg = 1,
            },
        },
        .data_width = EXAMPLE_RGB_DATA_WIDTH,
        .bits_per_pixel = EXAMPLE_RGB_BIT_PER_PIXEL,
        .num_fbs = num_fbs,
#if CONFIG_HMI_STATIC_RGB_PROBE
        .bounce_buffer_size_px = PROBE_PIXELS,
#else
        .bounce_buffer_size_px = EXAMPLE_RGB_BOUNCE_BUFFER_SIZE,
#endif
        .sram_trans_align = 4,
        .psram_trans_align = 64,
        .hsync_gpio_num = EXAMPLE_LCD_IO_RGB_HSYNC,
        .vsync_gpio_num = EXAMPLE_LCD_IO_RGB_VSYNC,
        .de_gpio_num = EXAMPLE_LCD_IO_RGB_DE,
        .pclk_gpio_num = EXAMPLE_LCD_IO_RGB_PCLK,
        .disp_gpio_num = EXAMPLE_LCD_IO_RGB_DISP,
        .data_gpio_nums = {
            EXAMPLE_LCD_IO_RGB_DATA0,
            EXAMPLE_LCD_IO_RGB_DATA1,
            EXAMPLE_LCD_IO_RGB_DATA2,
            EXAMPLE_LCD_IO_RGB_DATA3,
            EXAMPLE_LCD_IO_RGB_DATA4,
            EXAMPLE_LCD_IO_RGB_DATA5,
            EXAMPLE_LCD_IO_RGB_DATA6,
            EXAMPLE_LCD_IO_RGB_DATA7,
            EXAMPLE_LCD_IO_RGB_DATA8,
            EXAMPLE_LCD_IO_RGB_DATA9,
            EXAMPLE_LCD_IO_RGB_DATA10,
            EXAMPLE_LCD_IO_RGB_DATA11,
            EXAMPLE_LCD_IO_RGB_DATA12,
            EXAMPLE_LCD_IO_RGB_DATA13,
            EXAMPLE_LCD_IO_RGB_DATA14,
            EXAMPLE_LCD_IO_RGB_DATA15,
        },
        .flags = {
            .fb_in_psram = 1,
        },
    };

    ESP_ERROR_CHECK(esp_lcd_new_rgb_panel(&panel_config, panel_handle));
#if CONFIG_HMI_STATIC_RGB_PROBE
    /* Both buffers are complete before the first scan. No swaps or further writes. */
    void *first=NULL,*second=NULL;
    ESP_ERROR_CHECK(esp_lcd_rgb_panel_get_frame_buffer(*panel_handle,2,&first,&second));
    if(!first || !second || first==second)return ESP_ERR_INVALID_STATE;
    rgb_probe_fill(first,second);
    const esp_lcd_rgb_panel_event_callbacks_t callbacks={.on_vsync=probe_vsync};
    ESP_ERROR_CHECK(esp_lcd_rgb_panel_register_event_callbacks(*panel_handle,&callbacks,NULL));
#endif
    hmi_startup_trace(HMI_TRACE_BSP_PANEL_INIT);
    ESP_LOGI(TAG, "Initialize RGB LCD panel");
    ESP_ERROR_CHECK(esp_lcd_panel_init(*panel_handle));
    hmi_startup_trace(HMI_TRACE_BSP_PANEL_READY);
    ESP_LOGI(TAG, "RGB LCD panel initialized");

#if CONFIG_EXAMPLE_LCD_TOUCH_CONTROLLER_GT911
    hmi_startup_trace(HMI_TRACE_BSP_TOUCH_I2C_INIT);
    ESP_LOGI(TAG, "Initialize touch I2C master");
    ESP_ERROR_CHECK(i2c_master_init_if_needed());
    hmi_startup_trace(HMI_TRACE_BSP_TOUCH_I2C_READY);
    ESP_LOGI(TAG, "Touch I2C master ready");
    ESP_ERROR_CHECK(waveshare_esp32_s3_touch_reset());

    esp_lcd_panel_io_handle_t tp_io_handle = NULL;
    esp_lcd_panel_io_i2c_config_t tp_io_config = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
    tp_io_config.scl_speed_hz = 0;
    hmi_startup_trace(HMI_TRACE_BSP_TOUCH_PANEL_IO);
    ESP_LOGI(TAG, "Initialize I2C panel IO");
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_i2c((esp_lcd_i2c_bus_handle_t)I2C_MASTER_NUM, &tp_io_config, &tp_io_handle));

    hmi_startup_trace(HMI_TRACE_BSP_TOUCH_CONTROLLER_INIT);
    ESP_LOGI(TAG, "Initialize touch controller GT911");
    const esp_lcd_touch_config_t tp_cfg = {
        .x_max = EXAMPLE_LCD_H_RES,
        .y_max = EXAMPLE_LCD_V_RES,
        .rst_gpio_num = EXAMPLE_PIN_NUM_TOUCH_RST,
        .int_gpio_num = EXAMPLE_PIN_NUM_TOUCH_INT,
        .levels = {
            .reset = 0,
            .interrupt = 0,
        },
        .flags = {
            .swap_xy = 0,
            .mirror_x = 0,
            .mirror_y = 0,
        },
    };
    ESP_ERROR_CHECK(esp_lcd_touch_new_i2c_gt911(tp_io_handle, &tp_cfg, touch_handle));
    hmi_startup_trace(HMI_TRACE_BSP_TOUCH_READY);
    ESP_LOGI(TAG, "Touch controller initialized");
#endif

    return ESP_OK;
}

#if CONFIG_HMI_STATIC_RGB_PROBE
void waveshare_static_rgb_probe(void)
{
    esp_lcd_panel_handle_t panel=NULL;
    esp_lcd_touch_handle_t touch=NULL;
    /* Retain the normal board reset, expander, touch init and backlight sequence. */
    ESP_ERROR_CHECK(waveshare_esp32_s3_rgb_lcd_init(ESP_LV_ADAPTER_TEAR_AVOID_MODE_DOUBLE_DIRECT,
                                                   ESP_LV_ADAPTER_ROTATE_0,&panel,&touch));
    ESP_ERROR_CHECK(waveshare_rgb_lcd_backlight_on());
    ESP_LOGI(TAG,"RGB_STATIC ready pclk=%d rows=%d pixels=%d fbs=2 lvgl=off",
             EXAMPLE_LCD_PIXEL_CLOCK_HZ,CONFIG_HMI_STATIC_RGB_ROWS,PROBE_PIXELS);
    uint32_t prev=vsync_count;
    int64_t start=esp_timer_get_time();
    for(;;){
        vTaskDelay(pdMS_TO_TICKS(10000));
        const int64_t now=esp_timer_get_time();
        const uint32_t count=vsync_count;
        ESP_LOGI(TAG,"RGB_STATIC t_us=%lld dt_us=%lld vsync=%lu total=%lu",
                 (long long)now,(long long)(now-start),(unsigned long)(count-prev),(unsigned long)count);
        start=now;
        prev=count;
    }
}
#endif
