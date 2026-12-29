#pragma once
#include <Arduino.h>

class ESP32ServicePortal {
public:
    // Ajustes opcionales: establecer antes de begin().
    // Si un valor no es valido, la funcion devuelve false.
    bool setAPName(const char* ssid);           // Nombre del AP; 1..32 bytes
    bool setPassword(const char* password);     // Clave unica para AP y portal; 8..63 caracteres
    bool setAPTimeout(uint32_t seconds);        // Segundos de AP; 10..3600 (120 por defecto)
    bool setAPShutdownDelay(uint32_t seconds);  // Apagado tras conectar STA; 0..120 s (30 por defecto)
    bool setMaxAttempts(uint8_t attempts);      // Intentos fallidos; 1..20 (5 por defecto)
    bool setLockoutSeconds(uint32_t seconds);   // Bloqueo temporal; 10..3600 s (60 por defecto)

    bool begin();
    void print(const char* text);
    void println(const char* text);
    void print(const String& text);
    void println(const String& text);
    void println();
    bool connected() const;
    String ip() const;
    String ssid() const;
    void enableLED(int gpio);
    void disableLED();
    void refreshLED();
    void clearMonitor();
};
