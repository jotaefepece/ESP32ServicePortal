/*
	Borrado TOTAL de la partición NVS (No Volatile Storage).
	Cargue este sketch, lea el resultado en el Monitor Serie (115200)
	y después cargue de nuevo su programa principal.

	Este sketch NO inicia ESP32ServicePortal ni se conecta a Wi-Fi.
*/
#include <Arduino.h>
#include <nvs_flash.h>  // Incluída en el core Arduino-ESP32

void setup() {
  Serial.begin(115200);
  delay(1000);

  esp_err_t resultado = nvs_flash_erase();
  Serial.println(resultado == ESP_OK ? "NVS borrada por completo." : "Error al borrar NVS.");
}

void loop() {
 	delay(1000);
	Serial.println("Nada que ejecutar");
}
