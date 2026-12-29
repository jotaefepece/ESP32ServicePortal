/*
	PortalBásico - ESP32ServicePortal 0.8.0
	Funcionamiento sin configuracion adicional.

	Valores predeterminados:
		AP:          	ESP32-Service-Portal
		Clave AP:    	esp32service
		Clave web:   	igual a la del AP (sin usuario)
		Apagado AP: 	120 s como máximo; 30 s despues de conectar STA
		Fallos web: 	5; bloqueo temporal de 60 s

	Todos los parametros opcionales se establecen ANTES de portal.begin().
*/
#include <ESP32ServicePortal.h>

ESP32ServicePortal portal;
unsigned long ultimo = 0;

void setup() {
  Serial.begin(115200);
  // Opcionales (descomente lo que quiera cambiar):
  // portal.setAPName("ESP32-Service-Portal");	// SSID del punto de acceso (1..32 bytes)
  // portal.setPassword("esp32service");  		// Clave WPA2 y acceso web (8..63 caracteres)
  // portal.setAPTimeout(120);               	// Vida máxima del AP, en segundos (10..3600)
  // portal.setAPShutdownDelay(30);          	// Espera al conectar STA (0..120 segundos)
  // portal.setMaxAttempts(5);              	// Claves incorrectas consecutivas (1..20)
  // portal.setLockoutSeconds(60);          	// Duración del bloqueo HTTP tras errar el acceso (10..3600 s)

  portal.begin();
  portal.println("Ejemplo básico iniciado");
}
void loop() {
  if (millis() - ultimo >= 5000) {
    ultimo = millis();
    portal.println(portal.connected() ? "STA conectada" : "STA desconectada");
  }
}
