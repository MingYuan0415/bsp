#ifndef __ESP_CAM_CTLR_DVP_H__
#define __ESP_CAM_CTLR_DVP_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/gpio.h"

#define IRAM_ATTR
#define CAM_CLK_SRC_DEFAULT 1
#define CAM_CTLR_COLOR_YUV422_UYVY 11
#define CAM_CTLR_DATA_WIDTH_8 8

typedef void *esp_cam_ctlr_handle_t;

typedef struct
{
    void *buffer;
    size_t buflen;
    size_t received_size;
} esp_cam_ctlr_trans_t;

typedef struct
{
    bool (*on_get_new_trans)(esp_cam_ctlr_handle_t, esp_cam_ctlr_trans_t *, void *);
    bool (*on_trans_finished)(esp_cam_ctlr_handle_t, esp_cam_ctlr_trans_t *, void *);
} esp_cam_ctlr_evt_cbs_t;

typedef struct
{
    int data_width;
    gpio_num_t data_io[16];
    gpio_num_t vsync_io;
    gpio_num_t de_io;
    gpio_num_t pclk_io;
    gpio_num_t xclk_io;
} esp_cam_ctlr_dvp_pin_config_t;

typedef struct
{
    int ctlr_id;
    int clk_src;
    uint32_t h_res;
    uint32_t v_res;
    uint32_t input_data_color_type;
    uint32_t output_data_color_type;
    uint32_t cam_data_width;
    uint32_t external_xtal;
    uint32_t dma_burst_size;
    uint32_t bk_buffer_dis;
    const esp_cam_ctlr_dvp_pin_config_t *pin;
} esp_cam_ctlr_dvp_config_t;

esp_err_t esp_cam_new_dvp_ctlr(const esp_cam_ctlr_dvp_config_t *, esp_cam_ctlr_handle_t *);
esp_err_t esp_cam_ctlr_register_event_callbacks(esp_cam_ctlr_handle_t, const esp_cam_ctlr_evt_cbs_t *, void *);
esp_err_t esp_cam_ctlr_start(esp_cam_ctlr_handle_t);
esp_err_t esp_cam_ctlr_stop(esp_cam_ctlr_handle_t);
esp_err_t esp_cam_ctlr_del(esp_cam_ctlr_handle_t);
esp_err_t esp_cam_ctlr_enable(esp_cam_ctlr_handle_t);
esp_err_t esp_cam_ctlr_disable(esp_cam_ctlr_handle_t);
void *esp_cam_ctlr_alloc_buffer(esp_cam_ctlr_handle_t, size_t, uint32_t);

#endif /* __ESP_CAM_CTLR_DVP_H__ */
