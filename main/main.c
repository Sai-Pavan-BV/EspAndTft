#include "driver/gpio.h"
#include "esp_event_loop.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "lvgl.h"
#include "lvgl_helpers.h"
#include "nvs_flash.h"
#include <driver/ledc.h>
#include <esp_err.h>
#include <esp_sntp.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <string.h>
#include <sys/time.h>

#define tag "ESP"

static void guiTask(void *arg);
static void tickTask(void *arg);
static void set_brightness(uint8_t percent);
static void wifi_init();
static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data);
static void UpdateTime(void *arg);
static void http_send();

static EventGroupHandle_t wifi_event_group;
static lv_obj_t *name = NULL;

void app_main() {
    wifi_event_group = xEventGroupCreate(); // Create event group before tasks
    // xTaskCreatePinnedToCore(guiTask, "GUI", 4096, NULL, 2, NULL, 1);
    // xTaskCreatePinnedToCore(tickTask, "TICK", 2048, NULL, 4, NULL, 1);
    // xTaskCreatePinnedToCore(UpdateTime, "updateTime", 2048, NULL, 2, NULL, 0);
    wifi_init();
    for(int i=0;i<10;i++){
    http_send("hey", "http://192.168.0.110:5000/");
    vTaskDelay(3000/portTICK_PERIOD_MS);
    }
}

void pwm_init() {
    ledc_timer_config_t ledc_timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .timer_num = LEDC_TIMER_0,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .freq_hz = 1000,
        .clk_cfg = LEDC_AUTO_CLK
    };
    ledc_timer_config(&ledc_timer);

    ledc_channel_config_t ledc_channel = {
        .gpio_num = CONFIG_LV_DISP_PIN_BCKL,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
        .hpoint = 0
    };
    ledc_channel_config(&ledc_channel);
}

static void guiTask(void *arg) {
    lv_init();
    lvgl_driver_init();

    lv_color_t *buf1 = heap_caps_malloc(DISP_BUF_SIZE * sizeof(lv_color_t), MALLOC_CAP_DMA);
    lv_color_t *buf2 = heap_caps_malloc(DISP_BUF_SIZE * sizeof(lv_color_t), MALLOC_CAP_DMA);

    lv_disp_buf_t dis_buf;
    uint32_t size_in_px = DISP_BUF_SIZE;
    lv_disp_buf_init(&dis_buf, buf1, buf2, size_in_px);

    lv_disp_drv_t disp_drv;
    lv_disp_drv_init(&disp_drv);
    disp_drv.flush_cb = disp_driver_flush;
    disp_drv.rotated = 1;
    disp_drv.buffer = &dis_buf;
    lv_disp_drv_register(&disp_drv);
    pwm_init();
    set_brightness(50);

    while (true) {
        lv_task_handler();
        vTaskDelay(10 / portTICK_PERIOD_MS);
    }
    vTaskDelete(NULL);
}

static void set_brightness(uint8_t percent) {
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, percent * 255 / 100);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

static esp_err_t wifi_connect() {
    wifi_scan_config_t scan_config = {
        .ssid = 0, .bssid = 0, .channel = 0, .show_hidden = true
    };
    esp_wifi_scan_start(&scan_config, true);
    uint16_t ap_num = 0;
    esp_wifi_scan_get_ap_num(&ap_num);
    if (ap_num == 0) {
        ESP_LOGW(tag, "No APs found!");
        return ESP_ERR_NOT_FOUND;
    }
    wifi_ap_record_t *ap_records = malloc(sizeof(wifi_ap_record_t) * ap_num);
    esp_wifi_scan_get_ap_records(&ap_num, ap_records);
    int max_rssi = INT_MIN;
    uint16_t strong_ssd = 0;
    for (int i = 0; i < ap_num; i++) {
        if (ap_records[i].rssi > max_rssi) {
            max_rssi = ap_records[i].rssi;
            strong_ssd = i;
        }
    }
    printf("SSID: %s, RSSI: %d\n", ap_records[strong_ssd].ssid, ap_records[strong_ssd].rssi);
    if (!strcmp((char *)ap_records[strong_ssd].ssid, "Prabhakar")) {
        wifi_config_t wifi_conf = {
            .sta = {
                .ssid = "Prabhakar",
                .password = "9908123876",
            },
        };
        esp_wifi_set_config(ESP_IF_WIFI_STA, &wifi_conf);
        esp_wifi_connect();
    } else if (!strcmp((char *)ap_records[strong_ssd].ssid, "PRABHAKAR 2G")) {
        wifi_config_t wifi_conf = {
            .sta = {
                .ssid = "PRABHAKAR 2G",
                .password = "37504038",
            },
        };
        esp_wifi_set_config(ESP_IF_WIFI_STA, &wifi_conf);
        esp_wifi_connect();
    } else {
        free(ap_records);
        return ESP_ERR_NOT_FOUND;
    }
    free(ap_records);
    return ESP_OK;
}

static void tickTask(void *arg) {
    while (true) {
        vTaskDelay(10 / portTICK_PERIOD_MS);
        lv_tick_inc(10);
    }
    vTaskDelete(NULL);
}

static void wifi_init() {
    nvs_flash_init();
    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&cfg);
    esp_event_handler_instance_t instance_any_id;
    esp_event_handler_instance_t instance_got_ip;
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                        wifi_event_handler, NULL,
                                        &instance_got_ip);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_start();
    wifi_connect();
}

void sntp_start() {
    setenv("TZ", "IST-5:30", 1);
    tzset();
    sntp_setoperatingmode(SNTP_OPMODE_POLL);
    sntp_setservername(0, "pool.ntp.org");
    sntp_init();
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data) {
    static int retry_count = 0;
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        ESP_LOGI(tag, "WiFi STA Start: Connecting...");
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        if (retry_count < 10) {
            retry_count++;
            ESP_LOGI(tag, "WiFi Disconnected: Retrying... (%d/10)", retry_count);
            if (wifi_connect() != ESP_OK) {
                vTaskDelay(2000 / portTICK_PERIOD_MS);
                wifi_connect();
            }
        } else {
            ESP_LOGE(tag, "WiFi reconnect failed after 10 attempts.");
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(tag, "Got IP: " IPSTR, IP2STR(&event->ip_info.ip));
        xEventGroupSetBits(wifi_event_group, BIT0);
        retry_count = 0; // Reset on successful connection
    }
}

static void UpdateTime(void *arg) {
    time_t now;
    struct tm timeinfo;
    char strftime_buf[64];
    xEventGroupWaitBits(wifi_event_group, BIT0, pdFALSE, pdTRUE, portMAX_DELAY);
    sntp_start();
    static lv_obj_t *time_label = NULL;
    static lv_style_t time_style;
    if (time_label == NULL) {
        time_label = lv_label_create(lv_scr_act(), NULL);
        lv_style_init(&time_style);
        lv_style_set_text_color(&time_style, LV_STATE_DEFAULT, LV_COLOR_RED);
        lv_obj_add_style(time_label, LV_OBJ_PART_MAIN, &time_style);
        // Use the global name variable for alignment
        lv_obj_align(time_label, name, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 5);
    }
    while (true) {
        time(&now);
        localtime_r(&now, &timeinfo);
        if (timeinfo.tm_year > (2010 - 1900)) {
            strftime(strftime_buf, sizeof(strftime_buf), "%Y-%m-%d %H:%M:%S", &timeinfo);
            lv_label_set_text(time_label, strftime_buf);
        }
        vTaskDelay(1000 / portTICK_PERIOD_MS);
    }
}

static void http_send(char *req, char *url) {
    char package[256];
    snprintf(package, sizeof(package), "%s%s", url, req);
    xEventGroupWaitBits(wifi_event_group, BIT0, pdFALSE, pdTRUE, portMAX_DELAY);
    esp_http_client_config_t config = {
        .url = package,
        .method=HTTP_METHOD_GET
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    esp_err_t err = esp_http_client_open(client, 0);
    if (err == ESP_OK) {
        esp_http_client_fetch_headers(client);
        ESP_LOGI("HTTP", "Status=%d, content_length=%lld",
                 esp_http_client_get_status_code(client),
                 esp_http_client_get_content_length(client));
        char buffer[128];
        int total_read = 0;
        int read_len;
        printf("HTTP Response: ");
        do {
            read_len = esp_http_client_read(client, buffer, sizeof(buffer) - 1);
            if (read_len > 0) {
                buffer[read_len] = 0; // Null-terminate
                printf("%s", buffer);
                total_read += read_len;
            }
        } while (read_len > 0);
        printf("\n");
        fflush(stdout);
        if (total_read == 0) {
            printf("(No response body)\n");
            fflush(stdout);
        }
    } else {
        ESP_LOGE("HTTP", "HTTP GET request failed: %s", esp_err_to_name(err));
    }
    esp_http_client_cleanup(client);
}