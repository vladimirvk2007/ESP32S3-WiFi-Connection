#include <stdio.h>
#include <string.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/event_groups.h>

#include <esp_log.h>
#include <esp_wifi.h>
#include <esp_event.h>
#include <esp_netif.h>
#include <nvs_flash.h>
#include <nvs.h>

#include <esp_http_server.h>

static const char *TAG = "app";

#define WIFI_CONNECTED_EVENT BIT0

static EventGroupHandle_t wifi_event_group;
static TaskHandle_t clear_nvs_task_handle = NULL;

static void clear_nvs_task(void *param)
{
    /* Чекаємо 5 секунд після встановлення зв'язку */
    vTaskDelay(pdMS_TO_TICKS(5000));
    ESP_LOGI(TAG, "Erasing Wi-Fi credentials from NVS 5 seconds after connection...");

    nvs_handle_t handle;
    esp_err_t err = nvs_open("wifi_cfg", NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "NVS namespace wifi_cfg opened, erasing keys ssid and pass");
        err = nvs_erase_all(handle);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "nvs_erase_all failed: %s", esp_err_to_name(err));
        }
        err = nvs_commit(handle);
        nvs_close(handle);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "Wi-Fi credentials erased from NVS. Device is ready for new provisioning");
        } else {
            ESP_LOGE(TAG, "nvs_commit failed while erasing credentials: %s", esp_err_to_name(err));
        }
    } else {
        ESP_LOGE(TAG, "Failed to open NVS for erasing credentials: %s", esp_err_to_name(err));
    }

    clear_nvs_task_handle = NULL;
    vTaskDelete(NULL);
}

/* HTML форма для введення SSID та пароля */
static const char *HTML_FORM =
    "<!DOCTYPE html><html><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>Налаштування Wi-Fi</title>"
    "<style>"
    "body { font-family: Arial, sans-serif; display: flex; justify-content: center; align-items: center; min-height: 100vh; margin: 0; background: linear-gradient(135deg, #667eea 0%, #764ba2 100%); }"
    ".container { background: white; padding: 40px; border-radius: 10px; box-shadow: 0 10px 25px rgba(0,0,0,0.2); max-width: 400px; width: 100%; }"
    "h2 { color: #333; text-align: center; }"
    "form { display: flex; flex-direction: column; }"
    "label { font-weight: bold; margin-top: 15px; color: #333; }"
    "input[type='text'], input[type='password'] { padding: 10px; border: 1px solid #ddd; border-radius: 4px; font-size: 14px; margin-top: 5px; }"
    "input[type='submit'] { padding: 12px; background: #667eea; color: white; border: none; border-radius: 4px; font-size: 16px; cursor: pointer; margin-top: 20px; }"
    "input[type='submit']:hover { background: #764ba2; }"
    "</style>"
    "</head><body>"
    "<div class='container'>"
    "<h2>🌐 Налаштування ESP32-S3 Wi-Fi</h2>"
    "<form action='/save' method='POST'>"
    "<label>Імя мережи (SSID):</label>"
    "<input type='text' name='ssid' required>"
    "<label>Пароль:</label>"
    "<input type='password' name='pass'>"
    "<input type='submit' value='Зберегти і підключитися'>"
    "</form>"
    "</div>"
    "</body></html>";

/* Збереження параметрів Wi-Fi в NVS */
static esp_err_t save_wifi_creds_to_nvs(const char *ssid, const char *pass)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open("wifi_cfg", NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to open NVS: %s", esp_err_to_name(err));
        return err;
    }

    nvs_set_str(handle, "ssid", ssid);
    nvs_set_str(handle, "pass", pass);
    err = nvs_commit(handle);
    nvs_close(handle);

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Wi-Fi credentials saved to NVS");
    }
    return err;
}

/* GET / — повертаємо HTML-форму користувачу */
static esp_err_t root_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_send(req, HTML_FORM, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

/* POST /save — приймаємо дані форми та пишемо в NVS */
static esp_err_t save_post_handler(httpd_req_t *req)
{
    char buf[256] = {0};
    int ret = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (ret <= 0) {
        return ESP_FAIL;
    }
    buf[ret] = '\0';

    char ssid[33] = {0};
    char pass[65] = {0};

    /* Витягуємо значення полів форми */
    httpd_query_key_value(buf, "ssid", ssid, sizeof(ssid));
    httpd_query_key_value(buf, "pass", pass, sizeof(pass));

    ESP_LOGI(TAG, "Saving to NVS -> SSID: %s", ssid);
    save_wifi_creds_to_nvs(ssid, pass);

    /* Відповідаємо користувачу */
    const char *resp = "<h3>✓ Дані збережені! Пристрій перезавантажується і намагається підключитись...</h3>";
    httpd_resp_send(req, resp, HTTPD_RESP_USE_STRLEN);

    /* Невелика затримка, щоб браузер отримав відповідь, потім перезавантаження */
    vTaskDelay(pdMS_TO_TICKS(1500));
    esp_restart();
    return ESP_OK;
}

/* GET /save — перенаправляємо на форму */
static esp_err_t save_get_handler(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "/");
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

/* Запуск веб-сервера */
static httpd_handle_t start_webserver(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    httpd_handle_t server = NULL;

    if (httpd_start(&server, &config) == ESP_OK) {
        httpd_uri_t uri_get = {
            .uri      = "/",
            .method   = HTTP_GET,
            .handler  = root_get_handler,
            .user_ctx = NULL
        };
        httpd_uri_t uri_post = {
            .uri      = "/save",
            .method   = HTTP_POST,
            .handler  = save_post_handler,
            .user_ctx = NULL
        };
        httpd_register_uri_handler(server, &uri_get);
        httpd_uri_t uri_save_get = {
            .uri      = "/save",
            .method   = HTTP_GET,
            .handler  = save_get_handler,
            .user_ctx = NULL
        };
        httpd_register_uri_handler(server, &uri_post);
        httpd_register_uri_handler(server, &uri_save_get);
        ESP_LOGI(TAG, "Web server started on port 80");
        return server;
    }
    ESP_LOGE(TAG, "Failed to start web server");
    return NULL;
}

/* Завантаження параметрів Wi-Fi з NVS */
static esp_err_t load_wifi_creds_from_nvs(char *ssid, size_t ssid_len, char *pass, size_t pass_len)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open("wifi_cfg", NVS_READONLY, &handle);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "NVS namespace not found (first start)");
        return err;
    }

    err = nvs_get_str(handle, "ssid", ssid, &ssid_len);
    if (err == ESP_OK) {
        nvs_get_str(handle, "pass", pass, &pass_len);
    }
    nvs_close(handle);
    return err;
}

static void event_handler(void* arg, esp_event_base_t event_base, int32_t event_id, void* event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t* event = (ip_event_got_ip_t*) event_data;
        ESP_LOGI(TAG, "Got IP address: " IPSTR, IP2STR(&event->ip_info.ip));
        xEventGroupSetBits(wifi_event_group, WIFI_CONNECTED_EVENT);

        /* Запускаємо таск для видалення даних з NVS через 5 секунд після підключення */
        if (clear_nvs_task_handle == NULL) {
            ESP_LOGI(TAG, "Started task to erase Wi-Fi credentials in 5 seconds...");
            xTaskCreate(clear_nvs_task, "clear_nvs_task", 2048, NULL, tskIDLE_PRIORITY + 1, &clear_nvs_task_handle);
        }
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        ESP_LOGI(TAG, "Disconnected from Wi-Fi, retrying connection...");
        esp_wifi_connect();
    }
}

extern "C" void app_main(void)
{
    /* Ініціалізація NVS */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    /* Ініціалізація мережевого стека та циклу подій */
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    wifi_event_group = xEventGroupCreate();

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler, NULL));

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    /* Завантажуємо збережені параметри Wi-Fi */
    char ssid[33] = {0};
    char pass[65] = {0};
    esp_err_t wifi_err = load_wifi_creds_from_nvs(ssid, sizeof(ssid), pass, sizeof(pass));

    if (wifi_err == ESP_OK && strlen(ssid) > 0) {
        /* Параметри знайдені, підключаємось до роутера */
        ESP_LOGI(TAG, "Found saved Wi-Fi credentials, connecting to: %s", ssid);

        /* Створюємо тільки STA інтерфейс */
        esp_netif_create_default_wifi_sta();

        wifi_config_t wifi_config = {};
        strlcpy((char*)wifi_config.sta.ssid, ssid, sizeof(wifi_config.sta.ssid));
        strlcpy((char*)wifi_config.sta.password, pass, sizeof(wifi_config.sta.password));

        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
        ESP_ERROR_CHECK(esp_wifi_start());

        /* Чекаємо підключення до роутера */
        EventBits_t bits = xEventGroupWaitBits(wifi_event_group, WIFI_CONNECTED_EVENT, false, true, pdMS_TO_TICKS(10000));
        if (bits & WIFI_CONNECTED_EVENT) {
            ESP_LOGI(TAG, "ESP32-S3 connected to Wi-Fi successfully!");
        } else {
            ESP_LOGE(TAG, "Failed to connect to Wi-Fi, starting AP for provisioning");
            start_webserver();
            while (1) {
                vTaskDelay(pdMS_TO_TICKS(1000));
            }
        }
    } else {
        /* Параметри не знайдені, запускаємо SoftAP для налаштування через браузер */
        ESP_LOGI(TAG, "No Wi-Fi credentials found. Starting access point for provisioning.");

        /* Створюємо тільки AP інтерфейс */
        esp_netif_create_default_wifi_ap();

        wifi_config_t ap_config = {};
        strlcpy((char*)ap_config.ap.ssid, "ESP32-S3-SETUP", sizeof(ap_config.ap.ssid));
        ap_config.ap.authmode = WIFI_AUTH_OPEN;
        ap_config.ap.channel = 1;
        ap_config.ap.max_connection = 4;

        ESP_LOGI(TAG, "Setting AP mode");
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));

        ESP_LOGI(TAG, "Setting AP configuration");
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_config));

        ESP_LOGI(TAG, "Disabling power save mode");
        ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

        ESP_LOGI(TAG, "Starting Wi-Fi");
        ESP_ERROR_CHECK(esp_wifi_start());

        /* Невелика затримка для стабілізації AP */
        vTaskDelay(pdMS_TO_TICKS(500));

        ESP_LOGI(TAG, "Access point started!");
        ESP_LOGI(TAG, "SSID: ESP32-S3-SETUP");
        ESP_LOGI(TAG, "IP: 192.168.4.1");
        ESP_LOGI(TAG, "Open a browser at http://192.168.4.1");

        start_webserver();

        /* Нескінченний цикл, потім пристрій перезавантажиться після збереження параметрів */
        while (1) {
            vTaskDelay(pdMS_TO_TICKS(5000));
        }
    }
}
