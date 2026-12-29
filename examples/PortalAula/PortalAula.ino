/*
	PortalAula - AP individual para tarjetas a habilitar en un mismo espacio.
	El sufijo del SSID se obtiene de la MAC de cada ESP32.
*/
#include <ESP32ServicePortal.h>
ESP32ServicePortal portal;
char nombreAP[33];

void setup() {
  Serial.begin(115200);
  // ESP.getEfuseMac() es diferente para cada chip ESP32.
  // Usando los últimos 6 dígitos hexadecimales para distinguir tarjetas.
  uint32_t id = (uint32_t)(ESP.getEfuseMac() & 0xFFFFFFULL);
  snprintf(nombreAP, sizeof(nombreAP), "ESP32-%06lX", (unsigned long)id);

  portal.setAPName(nombreAP);           	// Personalizado: SSID distinto por placa.
  portal.setPassword("esp32service"); 		// Misma clave para AP y portal.
  portal.setAPTimeout(180);            		// 180 segundos para apagar el modo AP.
  portal.setAPShutdownDelay(15);       		// Apagar AP 15s despues de STA conectada.

  // Opcionales, mantienen el valor predeterminado si se omiten:
  // portal.setMaxAttempts(5);         // 5 errores consecutivos de acceso HTTP
  // portal.setLockoutSeconds(60);     // 60 s de bloqueo temporal por 5 errores de acceso.

  portal.begin();
  portal.println("Ejemplo Aula iniciado");
}
void loop() { // Ayuda para identificar el AP propio en un montón de redes similares.
  static unsigned long ultimo = 0;
  if (millis() - ultimo >= 10000) {
    ultimo = millis();
    Serial.printf("MAC del chip: %012llX\n",
                  (unsigned long long)ESP.getEfuseMac());
    Serial.printf("Nombre AP: %s\n", nombreAP);
  }
}
