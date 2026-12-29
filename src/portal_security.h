#ifndef PORTAL_SECURITY_H
#define PORTAL_SECURITY_H
#include <stdbool.h>
#include <stdint.h>
#include "esp_http_server.h"
#ifdef __cplusplus
extern "C" {
#endif
bool portal_security_set_max_attempts(uint8_t count);
bool portal_security_set_lockout_seconds(uint32_t seconds);
void portal_security_begin(void);
bool portal_security_is_authenticated(httpd_req_t *req);
bool portal_security_login(httpd_req_t *req, const char *password);
const char* portal_security_csrf_token(void);
bool portal_security_check_csrf(httpd_req_t *req, const char* supplied);
#ifdef __cplusplus
}
#endif
#endif
