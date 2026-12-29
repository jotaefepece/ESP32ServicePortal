#include "portal_security.h"
#include "wifi_manager.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdio.h>

/* Un token por sesion activa, sin usuarios ni contrasenas guardadas en NVS. */
#define SESSION_COOKIE "esp32portal"
#define SESSION_IDLE_SECONDS (30UL * 60UL)
static uint8_t max_attempts = 5;
static uint32_t lockout_seconds = 60;
static uint8_t failures = 0;
static TickType_t blocked_until = 0;
static TickType_t last_session_use = 0;
static bool session_active = false;
static char session_token[33] = {0};
static char csrf_token[33] = {0};

bool portal_security_set_max_attempts(uint8_t count) {
    if (count < 1 || count > 20) return false;
    max_attempts = count;
    return true;
}
bool portal_security_set_lockout_seconds(uint32_t seconds) {
    if (seconds < 10 || seconds > 3600) return false;
    lockout_seconds = seconds;
    return true;
}

static void new_token(char token[33]) {
    /* 128 bits independientes de esp_random(): token no predecible. */
    uint32_t parts[4] = {esp_random(), esp_random(), esp_random(), esp_random()};
    snprintf(token, 33, "%08lx%08lx%08lx%08lx",
             (unsigned long)parts[0], (unsigned long)parts[1],
             (unsigned long)parts[2], (unsigned long)parts[3]);
}

void portal_security_begin(void) {
    new_token(csrf_token);
    session_token[0] = 0;
    session_active = false;
    failures = 0;
    blocked_until = 0;
}
const char* portal_security_csrf_token(void) { return csrf_token; }

static bool equal_fixed(const char *a, const char *b) {
    size_t an = strlen(a), bn = strlen(b);
    if (an != bn) return false;
    unsigned diff = 0;
    for (size_t i = 0; i < an; ++i)
        diff |= (unsigned)((uint8_t)a[i] ^ (uint8_t)b[i]);
    return diff == 0;
}

/* Lee una cookie concreta; no acepta coincidencias parciales del nombre. */
static bool cookie_matches(const char *header, const char *expected) {
    const char *p = header;
    const size_t name_len = strlen(SESSION_COOKIE);
    while (*p) {
        while (*p == ';' || *p == ' ') p++;
        const char *end = strchr(p, ';');
        if (!end) end = p + strlen(p);
        if ((size_t)(end - p) == name_len + 1 + 32 &&
            strncmp(p, SESSION_COOKIE, name_len) == 0 && p[name_len] == '=') {
            char supplied[33];
            memcpy(supplied, p + name_len + 1, 32);
            supplied[32] = 0;
            bool ok = equal_fixed(supplied, expected);
            memset(supplied, 0, sizeof(supplied));
            return ok;
        }
        if (!*end) break;
        p = end + 1;
    }
    return false;
}

bool portal_security_is_authenticated(httpd_req_t *req) {
    if (!session_active) return false;
    TickType_t now = xTaskGetTickCount();
    if ((uint32_t)(now - last_session_use) >= pdMS_TO_TICKS(SESSION_IDLE_SECONDS * 1000UL)) {
        session_active = false;
        memset(session_token, 0, sizeof(session_token));
        return false;
    }
    char cookies[384] = {0};
    if (httpd_req_get_hdr_value_str(req, "Cookie", cookies, sizeof(cookies)) != ESP_OK)
        return false;
    bool ok = cookie_matches(cookies, session_token);
    memset(cookies, 0, sizeof(cookies));
    if (ok) last_session_use = now;
    return ok;
}

/* Pantalla corta para reintentar sin escribir una URL. */
static void login_error(httpd_req_t *req, const char *status, const char *message) {
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_sendstr_chunk(req,
        "<!doctype html><html lang='es'><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>Acceso</title><style>body{background:#f7f8fa;color:#1e293b;"
        "font:15px system-ui}main{max-width:340px;margin:12vh auto;padding:22px;"
        "background:#fff;border:1px solid #dce2e8}input,button{box-sizing:border-box;"
        "width:100%;padding:12px;margin-top:12px;font:inherit}button{background:#71866B;"
        "color:#fff;border:0}</style></head><body><main><p>");
    httpd_resp_sendstr_chunk(req, message);
    httpd_resp_sendstr_chunk(req,
        "</p><form action='/acceso' method='post'><input name='clave' type='password' "
        "maxlength='63' placeholder='Clave de acceso' required autocomplete='current-password'>"
        "<button type='submit'>Reintentar</button></form></main></body></html>");
    httpd_resp_sendstr_chunk(req, NULL);
}

static bool login_blocked(uint32_t *remaining) {
    if (!blocked_until) return false;
    TickType_t now = xTaskGetTickCount();
    if ((int32_t)(now - blocked_until) >= 0) {
        blocked_until = 0;
        failures = 0;
        return false;
    }
    *remaining = (uint32_t)(blocked_until - now) / configTICK_RATE_HZ + 1;
    return true;
}

bool portal_security_login(httpd_req_t *req, const char *password) {
    uint32_t remaining = 0;
    if (login_blocked(&remaining)) {
        char retry[16];
        snprintf(retry, sizeof(retry), "%lu", (unsigned long)remaining);
        httpd_resp_set_hdr(req, "Retry-After", retry);
        login_error(req, "429 Too Many Requests", "Acceso bloqueado. Espere un momento.");
        return false;
    }
    const char *expected = wifi_obtener_portal_password();
    if (!password || !equal_fixed(password, expected)) {
        if (++failures >= max_attempts) {
            blocked_until = xTaskGetTickCount() + pdMS_TO_TICKS(lockout_seconds * 1000UL);
            char retry[16];
            snprintf(retry, sizeof(retry), "%lu", (unsigned long)lockout_seconds);
            httpd_resp_set_hdr(req, "Retry-After", retry);
            login_error(req, "429 Too Many Requests", "Acceso bloqueado. Espere un momento.");
        } else {
            login_error(req, "401 Unauthorized", "Clave incorrecta.");
        }
        return false;
    }
    failures = 0;
    blocked_until = 0;
    /* Un nuevo acceso invalida la sesion previa. */
    new_token(session_token);
    session_active = true;
    last_session_use = xTaskGetTickCount();
    char cookie[112];
    snprintf(cookie, sizeof(cookie), SESSION_COOKIE "=%s; Path=/; HttpOnly; SameSite=Strict", session_token);
    httpd_resp_set_hdr(req, "Set-Cookie", cookie);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/");
    httpd_resp_send(req, NULL, 0);
    return true;
}

bool portal_security_check_csrf(httpd_req_t *req, const char *supplied) {
    char hdr[48] = {0};
    const char *token = supplied;
    if (!token && httpd_req_get_hdr_value_str(req, "X-Portal-CSRF", hdr, sizeof(hdr)) == ESP_OK)
        token = hdr;
    if (token && equal_fixed(csrf_token, token)) return true;
    httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Solicitud no autorizada");
    return false;
}
