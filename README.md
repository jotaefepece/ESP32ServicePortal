# ESP32ServicePortal

Biblioteca para **Arduino IDE** que permite configurar, administrar y 
recuperar la conexión Wi-Fi de un ESP32 desde un navegador, sin depender del puerto serie.

**Versión 0.8.0**

## Funcionamiento

1. Al encender, el ESP32 activa temporalmente un punto de acceso (AP).
2. Desde un navegador se pueden buscar y configurar redes Wi-Fi.
3. Las credenciales se guardan en memoria NVS y permanecen después de reiniciar.
4. Al establecer conexión Wi-Fi (STA), el AP se desactiva automáticamente.
5. Si se pierde la conexión, el ESP32 continúa intentando recuperarla.
6. El portal y su monitor permanecen accesibles desde la IP del ESP32 en la red local.

El AP también se desactiva al alcanzar su tiempo máximo, aunque no se haya configurado una red. 
Puede volver a habilitarse desde el portal autenticado o mediante un reinicio de tarjeta, según el estado de conexión.

## Instalación

**Desde Arduino Library Manager:**

1. Abrir Arduino IDE.
2. Seleccionar **Programa → Incluir Librería → Administrar bibliotecas**.
3. Buscar `ESP32ServicePortal`.
4. Instalar la versión disponible.

**Instalación manual:** descargar el ZIP desde [GitHub](https://github.com/jotaefepece/ESP32ServicePortal/releases) y utilizar **Añadir biblioteca .ZIP**.

Evitar mantener dos versiones de la biblioteca instaladas simultáneamente.

## Ejemplo básico

```cpp
#include <ESP32ServicePortal.h>

ESP32ServicePortal portal;

void setup() {
  Serial.begin(115200);

  portal.begin();
}

void loop() {
}
```

Con este código, el ESP32 inicia automáticamente la gestión Wi-Fi y el portal web.

## Acceso predeterminado

| Parámetro | Valor |
|---|---|
| Nombre del AP | `ESP32-Service-Portal` |
| Contraseña | `esp32service` |
| Dirección del portal | `http://192.168.4.1` |
| Tiempo máximo del AP | 120 segundos |
| Apagado tras conectar STA | 30 segundos |

**La misma contraseña permite conectarse al AP e ingresar al portal web.** No se requiere nombre de usuario.

## Configuración opcional

Los parámetros pueden modificarse antes de iniciar el servicio:

```cpp
void setup() {
  Serial.begin(115200);

  portal.setAPName("ESP32-Aula01");    // Nombre del AP
  portal.setPassword("MiClave2026");   // Contraseña del AP y portal
  portal.setAPTimeout(120);            // Duración máxima del AP, en segundos
  portal.setAPShutdownDelay(30);       // Espera para apagar AP tras conectar STA
  portal.setMaxAttempts(5);            // Intentos fallidos permitidos
  portal.setLockoutSeconds(60);        // Duración del bloqueo, en segundos, tras ingresos fallidos.

  portal.begin();
}
```

Todos los parámetros son opcionales. Si no se definen, se utilizan los valores predeterminados.

## Ejemplos incluidos

| Ejemplo | Descripción |
|---|---|
| `PortalBasico` | Inicialización sencilla del servicio Wi-Fi. |
| `PortalFunciones` | Funciones disponibles y parámetros configurables. |
| `PortalAula` | Identificación individual mediante MAC y nombre AP. |
| `BorrarWiFiGuardada` | Elimina las credenciales Wi-Fi almacenadas por la biblioteca. |
| `BorrarNVSCompleta` | Borra toda la partición NVS, incluidos los datos de otras aplicaciones. |

Los ejemplos están disponibles en **Archivo → Ejemplos → ESP32ServicePortal**.

## Funciones disponibles

**Gestión y configuración:**

- `begin()`
- `connected()`
- `ip()`
- `ssid()`
- `setAPName()`
- `setPassword()`
- `setAPTimeout()`
- `setAPShutdownDelay()`
- `setMaxAttempts()`
- `setLockoutSeconds()`

**Monitor y LED:**

- `print()`
- `println()`
- `clearMonitor()`
- `enableLED()`
- `disableLED()`
- `refreshLED()`

## Seguridad

- Acceso al portal mediante una única contraseña y sesión temporal.
- Bloqueo temporal después de varios intentos fallidos.
- Protección de las operaciones de configuración.
- Apagado automático del AP y reconexión STA independiente.
- Almacenamiento persistente de credenciales mediante NVS.

**Importante:** el portal utiliza HTTP, sin cifrado de transporte. 
Se recomienda utilizarlo en redes locales confiables y cambiar la contraseña predeterminada. 
El cifrado de NVS depende de la configuración del dispositivo.

## Compatibilidad

Biblioteca desarrollada para ESP32 utilizando componentes de ESP-IDF.

Placas utilizadas en las pruebas:

- ESP32-WROVER
- ESP32-S2
- ESP32-S3

## Código fuente

https://github.com/jotaefepece/ESP32ServicePortal

## Licencia

MIT License.

Copyright (c) 2026 José Poblete Cabezas.
