/*
	PortalFunciones - ESP32ServicePortal 0.8.0.
	No requiere sensores ni equipos externos.
*/
#include <ESP32ServicePortal.h>
ESP32ServicePortal portal;
unsigned long ultimo = 0;
bool ultimoEstado = false;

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
  portal.print("Portal ");                 // Imprime sin salto de linea
  portal.println("funciones iniciado");    // Imprime con salto de linea
  portal.println(String("API Arduino disponible"));
  portal.println();                        // Linea vacia

  // portal.enableLED(2);   // Opcional: solo si GPIO2 es salida valida en SU placa.
  // portal.disableLED();   // Desactiva el indicador configurado.
  // portal.clearMonitor(); // Borra el historial del monitor (no el de la consola serie).
}
void loop() {
  bool actual = portal.connected();        // true si STA tiene una IP asignada.
  if (actual != ultimoEstado) {
    ultimoEstado = actual;
    portal.refreshLED();                  // Actualiza el LED, si se ha habilitado.
    portal.println(actual ? "STA conectada" : "STA desconectada");
    if (actual) {
      portal.println(String("Red: ") + portal.ssid());
      portal.println(String("IP: ") + portal.ip());
    }
  }
  if (millis() - ultimo >= 15000) {
    ultimo = millis();
    portal.println("Programa principal activo");
  }
}
