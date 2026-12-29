#ifndef WIFI_MANAGER_H
#define WIFI_MANAGER_H
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_wifi.h"
#ifdef __cplusplus
extern "C" {
#endif

bool wifi_set_ap_name(const char* ssid);
bool wifi_set_portal_password(const char* password);
bool wifi_set_ap_timeout(uint32_t seconds);
bool wifi_set_ap_shutdown_delay(uint32_t seconds);
const char* wifi_obtener_ap_nombre(void);
const char* wifi_obtener_portal_password(void);

void inicializar_wifi(void);
void iniciar_wifi_ap(void);
void escanear_redes_wifi(void);
esp_err_t conectar_wifi_sta(const char* ssid, const char* password);
void limpiar_wifi_sta(void);
esp_err_t wifi_entrar_modo_configuracion(void);
bool wifi_esta_conectado(void);
bool wifi_ap_esta_activo(void);
const char* wifi_obtener_ssid(void);
const char* wifi_obtener_ip(void);
uint16_t wifi_obtener_cantidad_redes(void);
const char* wifi_obtener_red(uint16_t indice);
#ifdef __cplusplus
}
#endif
#endif
