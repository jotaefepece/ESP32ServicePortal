#include "wifi_manager.h"
#include "portal_monitor.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#define TAG "PORTAL_WIFI"

/* Configuration: supplied by Arduino sketch before begin(). */
static char ap_name[33] = "ESP32-Service-Portal";
static char ap_password[64] = "esp32service";
static uint32_t ap_timeout_seconds = 120;
static uint32_t ap_shutdown_delay_seconds = 30;

/* STA password never goes into logs or HTTP responses. */
static char wifi_ssid[33] = "";
static char wifi_password[65] = "";
static char wifi_ip[16] = "";
static volatile bool wifi_conectado = false;
static volatile bool ap_activo = false;
static SemaphoreHandle_t radio;
static volatile bool auto_reconectar = true;
static volatile bool sta_suspendida = false;
static volatile bool credenciales_pendientes = false;
static bool tarea_iniciada = false;
static TickType_t ap_desde = 0;
static TickType_t sta_conectada_desde = 0;
static TickType_t proximo_intento = 0;
/* Solo el servidor HTTP lee y sustituye esta lista. */
typedef char nombre_red_t[33];
static nombre_red_t *redes_wifi;
static uint16_t cantidad_redes_wifi = 0;

bool wifi_set_ap_name(const char *s) {
    if (!s) return false;
    size_t n = strlen(s);
    if (n < 1 || n > 32) return false;
    memcpy(ap_name, s, n + 1);
    return true;
}
bool wifi_set_portal_password(const char *s) {
    if (!s) return false;
    size_t n = strlen(s);
    if (n < 8 || n > 63) return false;
    memcpy(ap_password, s, n + 1);
    return true;
}
bool wifi_set_ap_timeout(uint32_t s) {
    if (s < 10 || s > 3600) return false;
    ap_timeout_seconds = s; return true;
}
bool wifi_set_ap_shutdown_delay(uint32_t s) {
    if (s > 120) return false;
    ap_shutdown_delay_seconds = s; return true;
}
const char *wifi_obtener_ap_nombre(void) { return ap_name; }
const char *wifi_obtener_portal_password(void) { return ap_password; }

static void guardar_credenciales(void) {
    nvs_handle_t nvs;
    if (nvs_open("portal_wifi", NVS_READWRITE, &nvs) != ESP_OK) return;
    esp_err_t a = nvs_set_str(nvs, "ssid", wifi_ssid);
    esp_err_t b = nvs_set_str(nvs, "password", wifi_password);
    if (a == ESP_OK && b == ESP_OK && nvs_commit(nvs) == ESP_OK)
        ESP_LOGI(TAG, "Credenciales STA guardadas en NVS");
    else ESP_LOGW(TAG, "No se pudieron guardar credenciales STA");
    nvs_close(nvs);
}

static bool cargar_credenciales(void) {
    nvs_handle_t nvs;
    if (nvs_open("portal_wifi", NVS_READONLY, &nvs) != ESP_OK) return false;
    char ssid[33] = {0};
    char password[65] = {0};
    size_t a = sizeof(ssid), b = sizeof(password);
    bool ok = nvs_get_str(nvs, "ssid", ssid, &a) == ESP_OK &&
              nvs_get_str(nvs, "password", password, &b) == ESP_OK && ssid[0];
    nvs_close(nvs);
    if (ok) {
        memcpy(wifi_ssid, ssid, sizeof(wifi_ssid));
        memcpy(wifi_password, password, sizeof(wifi_password));
        ESP_LOGI(TAG, "Credenciales STA recuperadas de NVS");
    }
    memset(password, 0, sizeof(password));
    return ok;
}

static esp_err_t aplicar_sta_guardada(void) {
    if (!cargar_credenciales()) return ESP_ERR_NOT_FOUND;
    wifi_config_t saved = {0};
    memcpy(saved.sta.ssid, wifi_ssid, strlen(wifi_ssid));
    memcpy(saved.sta.password, wifi_password, strlen(wifi_password));
    esp_err_t e = esp_wifi_set_config(WIFI_IF_STA, &saved);
    memset(&saved, 0, sizeof(saved));
    return e;
}

static void desactivar_ap(void) {
    if (!ap_activo) return;
    /* Keep the radio and STA reconnect loop running. */
    esp_err_t e = esp_wifi_set_mode(WIFI_MODE_STA);
    if (e == ESP_OK) {
        ap_activo = false;
        ESP_LOGI(TAG, "AP desactivado; STA sigue operativo");
    } else ESP_LOGW(TAG, "Error desactivando AP: %s", esp_err_to_name(e));
}

static void tarea_wifi(void *arg) {
    (void)arg;
    for (;;) {
        if (xSemaphoreTake(radio, portMAX_DELAY) != pdTRUE) continue;
        TickType_t ahora = xTaskGetTickCount();
        if (ap_activo) {
            bool expirado = ((uint32_t)(ahora - ap_desde) >= ap_timeout_seconds * configTICK_RATE_HZ);
            bool sta_lista = wifi_conectado &&
                ((int32_t)(ahora - sta_conectada_desde) >= (int32_t)(ap_shutdown_delay_seconds * configTICK_RATE_HZ));
            if (expirado || sta_lista) {
                desactivar_ap();
                if (expirado && sta_suspendida) {
                    /* Switching networks was abandoned. Recover old NVS network. */
                    sta_suspendida = false;
                    auto_reconectar = true;
                    credenciales_pendientes = false;
                    esp_wifi_disconnect();
                    if (aplicar_sta_guardada() != ESP_OK) {
                        ESP_LOGI(TAG, "AP agotado sin STA guardada; reinicio necesario para configurar");
                        auto_reconectar = false;
                    }
                    proximo_intento = ahora;
                } else if (expirado && !wifi_conectado && credenciales_pendientes) {
                    /* A new STA candidate failed. Fall back to the previously stored one, if any. */
                    credenciales_pendientes = false;
                    esp_wifi_disconnect();
                    if (aplicar_sta_guardada() != ESP_OK) auto_reconectar = false;
                    proximo_intento = ahora;
                }
            }
        }
        if (!wifi_conectado && !sta_suspendida && auto_reconectar &&
            wifi_ssid[0] && (int32_t)(ahora - proximo_intento) >= 0) {
            proximo_intento = ahora + pdMS_TO_TICKS(15000);
            esp_err_t e = esp_wifi_connect();
            if (e != ESP_OK && e != ESP_ERR_WIFI_CONN)
                ESP_LOGW(TAG, "Reconexion STA: %s", esp_err_to_name(e));
        }
        xSemaphoreGive(radio);
        vTaskDelay(pdMS_TO_TICKS(250));
    }
}

static void wifi_event_handler(void *arg, esp_event_base_t base,
                               int32_t event_id, void *event_data) {
    (void)arg;
    if (base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_conectado = false;
        wifi_ip[0] = 0;
        sta_conectada_desde = 0;
        proximo_intento = xTaskGetTickCount() + pdMS_TO_TICKS(3000);
        portal_led_update();
        wifi_event_sta_disconnected_t *e = (wifi_event_sta_disconnected_t *)event_data;
        ESP_LOGW(TAG, "STA desconectada. Razon: %d", e ? e->reason : -1);
        /* Deliberately do NOT reopen the AP on an unexpected disconnect. */
    }
    if (base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)event_data;
        snprintf(wifi_ip, sizeof(wifi_ip), IPSTR, IP2STR(&e->ip_info.ip));
        sta_conectada_desde = xTaskGetTickCount();
        wifi_conectado = true;
        sta_suspendida = false;
        if (credenciales_pendientes) {
            guardar_credenciales();
            credenciales_pendientes = false;
        }
        portal_led_update();
        ESP_LOGI(TAG, "STA conectada. IP: %s", wifi_ip);
    }
}

void inicializar_wifi(void) {
    radio = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(radio ? ESP_OK : ESP_ERR_NO_MEM);
    esp_netif_create_default_wifi_ap();
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    wifi_config_t blank = {0};
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &blank));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                &wifi_event_handler, NULL));
    aplicar_sta_guardada();
}

void iniciar_wifi_ap(void) {
    wifi_config_t cfg = {0};
    size_t name_length = strlen(ap_name);
    memcpy(cfg.ap.ssid, ap_name, name_length);
    cfg.ap.ssid_len = name_length;
    cfg.ap.channel = 1;
    cfg.ap.max_connection = 4;
    cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    memcpy(cfg.ap.password, ap_password, strlen(ap_password));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
    memset(&cfg, 0, sizeof(cfg));
    ap_activo = true;
    ap_desde = xTaskGetTickCount();
    proximo_intento = xTaskGetTickCount() + pdMS_TO_TICKS(15000);
    if (wifi_ssid[0]) {
        esp_err_t e = esp_wifi_connect();
        if (e != ESP_OK && e != ESP_ERR_WIFI_CONN)
            ESP_LOGW(TAG, "Inicio STA: %s", esp_err_to_name(e));
    }
    if (!tarea_iniciada) {
        if (xTaskCreate(tarea_wifi, "portal_wifi", 4096, NULL, 5, NULL) == pdPASS)
            tarea_iniciada = true;
        else ESP_LOGE(TAG, "No se pudo iniciar tarea Wi-Fi");
    }
    ESP_LOGI(TAG, "AP iniciado: %s (tiempo %lu s)", ap_name, (unsigned long)ap_timeout_seconds);
}

static esp_err_t leer_redes(void) {
    uint16_t total = 0, usadas = 0;
    esp_err_t e = esp_wifi_scan_get_ap_num(&total);
    nombre_red_t *lista = NULL;
    if (e == ESP_OK && total) {
        lista = calloc(total, sizeof(*lista));
        if (!lista) e = ESP_ERR_NO_MEM;
    }
    /* Leer un registro por vez para conservar solo los SSID visibles. */
    for (uint16_t i = 0; e == ESP_OK && i < total; ++i) {
        wifi_ap_record_t ap;
        e = esp_wifi_scan_get_ap_record(&ap);
        if (e != ESP_OK) break;
        ap.ssid[32] = 0;
        const char *ssid = (const char *)ap.ssid;
        if (!ssid[0]) continue;
        uint16_t j = 0;
        while (j < usadas && strcmp(lista[j], ssid) != 0) ++j;
        if (j == usadas) memcpy(lista[usadas++], ssid, strlen(ssid) + 1);
    }
    if (e != ESP_OK) {
        esp_wifi_clear_ap_list();
        free(lista);
        return e;
    }
    /* Un fallo transitorio no debe vaciar el selector. */
    if (usadas) {
        free(redes_wifi);
        redes_wifi = lista;
        cantidad_redes_wifi = usadas;
    } else {
        free(lista);
    }
    ESP_LOGI(TAG, "Redes encontradas: %u", (unsigned)usadas);
    return ESP_OK;
}

void escanear_redes_wifi(void) {
    if (xSemaphoreTake(radio, portMAX_DELAY) != pdTRUE) return;
    /* Esperar a que termine el intento STA sin cortar la conexión.
       Entre reintentos se permite comprobar el vencimiento del AP. */
    esp_err_t e = ESP_ERR_WIFI_STATE;
    for (int i = 0; i < 16 && ap_activo; ++i) {
        e = esp_wifi_scan_start(NULL, true);
        if (e != ESP_ERR_WIFI_STATE) break;
        proximo_intento = xTaskGetTickCount() + pdMS_TO_TICKS(1000);
        xSemaphoreGive(radio);
        vTaskDelay(pdMS_TO_TICKS(250));
        if (xSemaphoreTake(radio, portMAX_DELAY) != pdTRUE) return;
    }
    if (e == ESP_OK) e = leer_redes();
    if (e != ESP_OK) ESP_LOGW(TAG, "Escaneo: %s", esp_err_to_name(e));
    if (!wifi_conectado && auto_reconectar && !sta_suspendida)
        proximo_intento = xTaskGetTickCount() + pdMS_TO_TICKS(1000);
    xSemaphoreGive(radio);
}

static esp_err_t iniciar_conexion(const char *ssid, const char *password) {
    if (!ssid || !password) return ESP_ERR_INVALID_ARG;
    size_t n = strlen(ssid), p = strlen(password);
    if (!n || n > 32 || p > 63) return ESP_ERR_INVALID_ARG;
    wifi_config_t cfg = {0};
    memcpy(cfg.sta.ssid, ssid, n);
    memcpy(cfg.sta.password, password, p);
    /* Do not overwrite the previous successful credentials in NVS until GOT_IP. */
    /* Una reconexión a la red guardada puede seguir en curso. */
    if (wifi_conectado || (!sta_suspendida && wifi_ssid[0])) esp_wifi_disconnect();
    esp_err_t e = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    memset(&cfg, 0, sizeof(cfg));
    if (e != ESP_OK) return e;
    memcpy(wifi_ssid, ssid, n);
    wifi_ssid[n] = 0;
    memcpy(wifi_password, password, p);
    wifi_password[p] = 0;
    sta_suspendida = false;
    auto_reconectar = true;
    credenciales_pendientes = true;
    wifi_conectado = false;
    wifi_ip[0] = 0;
    proximo_intento = xTaskGetTickCount() + pdMS_TO_TICKS(15000);
    ESP_LOGI(TAG, "Solicitada conexion STA a SSID: %s", wifi_ssid);
    return esp_wifi_connect();
}

esp_err_t conectar_wifi_sta(const char *ssid, const char *password) {
    if (xSemaphoreTake(radio, portMAX_DELAY) != pdTRUE) return ESP_FAIL;
    esp_err_t e = ap_activo ? iniciar_conexion(ssid, password) : ESP_ERR_INVALID_STATE;
    xSemaphoreGive(radio);
    return e;
}

void limpiar_wifi_sta(void) {
    auto_reconectar = false;
    sta_suspendida = true;
    credenciales_pendientes = false;
    esp_wifi_disconnect();
    wifi_config_t blank = {0};
    esp_wifi_set_config(WIFI_IF_STA, &blank);
    wifi_conectado = false;
    wifi_ip[0] = 0;
    nvs_handle_t nvs;
    if (nvs_open("portal_wifi", NVS_READWRITE, &nvs) == ESP_OK) {
        nvs_erase_all(nvs); nvs_commit(nvs); nvs_close(nvs);
    }
    memset(wifi_ssid, 0, sizeof(wifi_ssid));
    memset(wifi_password, 0, sizeof(wifi_password));
}

esp_err_t wifi_entrar_modo_configuracion(void) {
    /* Explicit authenticated request from STA. Preserve old NVS credentials. */
    if (xSemaphoreTake(radio, portMAX_DELAY) != pdTRUE) return ESP_FAIL;
    esp_err_t e = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (e != ESP_OK) {
        xSemaphoreGive(radio);
        return e;
    }
    ap_activo = true;
    ap_desde = xTaskGetTickCount();
    sta_suspendida = true;
    auto_reconectar = false;
    credenciales_pendientes = false;
    esp_wifi_disconnect();
    wifi_conectado = false;
    wifi_ip[0] = 0;
    xSemaphoreGive(radio);
    ESP_LOGI(TAG, "AP de configuracion solicitado. SSID: %s", ap_name);
    return ESP_OK;
}

bool wifi_esta_conectado(void) { return wifi_conectado; }
bool wifi_ap_esta_activo(void) { return ap_activo; }
const char *wifi_obtener_ssid(void) { return wifi_ssid; }
const char *wifi_obtener_ip(void) { return wifi_ip; }
uint16_t wifi_obtener_cantidad_redes(void) { return cantidad_redes_wifi; }
const char *wifi_obtener_red(uint16_t indice) {
    return indice < cantidad_redes_wifi ? redes_wifi[indice] : "";
}
