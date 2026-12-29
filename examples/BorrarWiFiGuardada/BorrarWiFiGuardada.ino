/*
	Borra solo la red Wi-Fi guardada por ESP32ServicePortal.
	No borra otras preferencias de la tarjeta.
	1. Cargue este ejemplo y abra el Monitor Serie (115200).
	2. Espere el mensaje de confirmación.
	3. Cargue de nuevo el programa principal del portal.

	Este sketch NO inicia ESP32ServicePortal ni se conecta a Wi-Fi.
*/
#include <Arduino.h>
#include <Preferences.h>  // Incluida en el core Arduino-ESP32

void setup() {
  Serial.begin(115200);
  delay(1000);

  Preferences memoria;
  if (!memoria.begin("portal_wifi", false)) {
    Serial.println("Error al abrir NVS.");
    return;
  }

  bool borrado = memoria.clear(); // Borra SSID y clave guardados por el portal.
  memoria.end();
  Serial.println(borrado ? "Red Wi-Fi guardada eliminada." : "No se pudo borrar la red.");
}

void loop() {
	delay(1000);
	Serial.println("Nada que ejecutar");
}
