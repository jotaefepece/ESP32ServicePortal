#include "dashboard.h"
#include "wifi_manager.h"
#include "portal_monitor.h"
#include "portal_security.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "lwip/sockets.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAG "PORTAL_HTTP"
static httpd_handle_t server = NULL;

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static bool decode(const char *src, char *dst, size_t cap) {
    size_t j = 0;
    for (size_t i = 0; src[i]; ++i) {
        unsigned char ch = (unsigned char)src[i];
        if (ch == '%') {
            if (!src[i+1] || !src[i+2]) return false;
            int a = hexval(src[i+1]), b = hexval(src[i+2]);
            if (a < 0 || b < 0) return false;
            ch = (unsigned char)((a << 4) | b);
            i += 2;
        } else if (ch == '+') ch = ' ';
        if (!ch || j+1 >= cap) return false;
        dst[j++] = (char)ch;
    }
    dst[j] = 0;
    return true;
}
static bool field(const char *body, const char *name, char *out, size_t cap) {
    size_t n = strlen(name);
    for (const char *p = body; *p;) {
        const char *end = strchr(p, '&');
        if (!end) end = p + strlen(p);
        if ((size_t)(end-p) > n && !strncmp(p,name,n) && p[n] == '=') {
            size_t len = (size_t)(end - (p+n+1));
            if (len > 511) return false;
            char encoded[512];
            memcpy(encoded, p+n+1, len); encoded[len]=0;
            return decode(encoded, out, cap);
        }
        if (!*end) break;
        p = end + 1;
    }
    return false;
}
static void escape_html(httpd_req_t *req, const char *s) {
    char out[256]; size_t used = 0;
    for (; *s; ++s) {
        const char *entity = NULL;
        switch (*s) {
            case '&': entity = "&amp;"; break;
            case '<': entity = "&lt;"; break;
            case '>': entity = "&gt;"; break;
            case '"': entity = "&quot;"; break;
            case '\'': entity = "&#39;"; break;
            default: break;
        }
        const char *p = entity ? entity : s;
        size_t n = entity ? strlen(entity) : 1;
        if (used+n >= sizeof(out)) {
            out[used] = 0; httpd_resp_sendstr_chunk(req, out); used=0;
        }
        memcpy(out+used,p,n); used += n;
    }
    if (used) { out[used]=0; httpd_resp_sendstr_chunk(req,out); }
}
static void common_headers(httpd_req_t *req) {
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
    httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
}
static bool gate(httpd_req_t *req) {
    if (!portal_security_is_authenticated(req)) {
        if (req->method == HTTP_GET) {
            httpd_resp_set_status(req, "303 See Other");
            httpd_resp_set_hdr(req, "Location", "/acceso");
            httpd_resp_send(req, NULL, 0);
        } else {
            httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Acceso requerido");
        }
        return false;
    }
    common_headers(req);
    return true;
}
static bool read_body(httpd_req_t *req, char *body, size_t cap) {
    if (req->content_len <= 0 || (size_t)req->content_len >= cap) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Formulario invalido"); return false;
    }
    int used = 0;
    while (used < req->content_len) {
        int n = httpd_req_recv(req, body+used, req->content_len-used);
        if (n <= 0) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Lectura incompleta"); return false; }
        used += n;
    }
    body[used] = 0;
    return true;
}
/* Pagina de acceso: solo clave, sin usuario. */
static esp_err_t access_page(httpd_req_t *req) {
    common_headers(req);
    if (portal_security_is_authenticated(req)) {
        httpd_resp_set_status(req, "303 See Other");
        httpd_resp_set_hdr(req, "Location", "/");
        return httpd_resp_send(req, NULL, 0);
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_sendstr(req,
        "<!doctype html><html lang='es'><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>Acceso - ESP32ServicePortal</title><style>"
        "body{margin:0;background:#f7f8fa;color:#1e293b;font:15px system-ui,sans-serif}"
        "main{max-width:360px;margin:12vh auto;padding:0 18px}"
        "article{background:#fff;border:1px solid #dce2e8;padding:24px;border-radius:3px}"
        "h1{font-size:21px;text-align:center}label{display:block;margin:12px 0 6px}"
        "input,button{box-sizing:border-box;width:100%;padding:12px;font:inherit;border-radius:3px}"
        "input{border:1px solid #b8c2ce}button{margin-top:16px;background:#71866B;color:#fff;"
        "border:1px solid #71866B;cursor:pointer}"
        "</style></head><body><main><article><h1>ESP32ServicePortal</h1>"
        "<form method='post' action='/acceso'>"
        "<label for='clave'>Clave de acceso</label>"
        "<input id='clave' name='clave' type='password' maxlength='63' required autocomplete='current-password'>"
        "<button type='submit'>Entrar</button></form></article></main></body></html>");
}
static esp_err_t access_login(httpd_req_t *req) {
    char body[256];
    if (!read_body(req, body, sizeof(body))) return ESP_OK;
    char password[64] = {0};
    bool ok = field(body, "clave", password, sizeof(password));
    memset(body, 0, sizeof(body));
    portal_security_login(req, ok ? password : NULL);
    memset(password, 0, sizeof(password));
    return ESP_OK;
}

static bool check_form_csrf(httpd_req_t *req, const char *body) {
    char token[40] = {0};
    if (!field(body, "csrf", token, sizeof(token))) {
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "CSRF requerido"); return false;
    }
    return portal_security_check_csrf(req, token);
}
static void form_csrf(httpd_req_t *req) {
    httpd_resp_sendstr_chunk(req, "<input type='hidden' name='csrf' value='");
    httpd_resp_sendstr_chunk(req, portal_security_csrf_token());
    httpd_resp_sendstr_chunk(req, "'>");
}

/* AP y STA pueden estar activos a la vez. Usar la IP local del socket. */
static bool desde_ap(httpd_req_t *req) {
    if (!wifi_ap_esta_activo()) return false;
    esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    esp_netif_ip_info_t info;
    struct sockaddr_storage local = {0};
    socklen_t len = sizeof(local);
    if (!ap || esp_netif_get_ip_info(ap, &info) != ESP_OK ||
        getsockname(httpd_req_to_sockfd(req), (struct sockaddr *)&local, &len) != 0)
        return !wifi_esta_conectado();
    if (local.ss_family == AF_INET)
        return ((struct sockaddr_in *)&local)->sin_addr.s_addr == info.ip.addr;
#if CONFIG_LWIP_IPV6
    if (local.ss_family == AF_INET6) {
        const struct in6_addr *ip = &((struct sockaddr_in6 *)&local)->sin6_addr;
        static const uint8_t v4map[12] = {0,0,0,0,0,0,0,0,0,0,0xff,0xff};
        return !memcmp(ip->s6_addr, v4map, sizeof(v4map)) &&
               !memcmp(ip->s6_addr + sizeof(v4map), &info.ip.addr, 4);
    }
#endif
    return false;
}

static const char estilo[] =
    "<style>*{box-sizing:border-box}body{margin:0;background:#f7f8fa;color:#1e293b;"
    "font:15px system-ui,sans-serif;line-height:1.5}main{max-width:560px;margin:36px auto;padding:0 18px}"
    "h1{text-align:center;font-size:22px}h2{font-size:17px;margin:0 0 12px}"
    "article{background:#fff;border:1px solid #dce2e8;border-radius:3px;padding:20px;margin:14px 0}"
    "label{display:block;margin:12px 0 5px;font-size:13px}"
    "select,input,button,.action{width:100%;padding:10px 12px;border-radius:3px;font:inherit}"
    "select,input{border:1px solid #b8c2ce;background:#fff;color:inherit;font-size:16px}"
    "button,.action{display:block;background:#71866B;color:white;border:1px solid #71866B;"
    "text-decoration:none;text-align:center;font-weight:600;margin-top:12px;cursor:pointer}"
    ".secondary{background:#fff;color:#334155;border:1px solid #b8c2ce}"
    "button:disabled,select:disabled{opacity:.6;cursor:wait}"
    "small{display:block;text-align:center;color:#64748b;margin-top:16px}"
    ".aviso{text-align:center;overflow-wrap:anywhere}.aviso p{margin:10px 0;color:#496455}"
    ".listo{background:#f0fdf4;border-color:#86c99b;color:#166534}"
    "[hidden]{display:none}@media(max-width:600px){main{margin:20px auto}article{padding:15px}}"
    "</style></head><body><main><h1>ESP32 Service Portal</h1>";

static void selector(httpd_req_t *req) {
    httpd_resp_sendstr_chunk(req, "<select id='redes' name='ssid' required>");
    for (uint16_t i = 0; i < wifi_obtener_cantidad_redes(); ++i) {
        const char *nombre = wifi_obtener_red(i);
        httpd_resp_sendstr_chunk(req, "<option value=\"");
        escape_html(req, nombre);
        httpd_resp_sendstr_chunk(req, "\">");
        escape_html(req, nombre);
        httpd_resp_sendstr_chunk(req, "</option>");
    }
    httpd_resp_sendstr_chunk(req, "</select>");
}

static bool error_conexion;
static esp_err_t home(httpd_req_t *req) {
    if (!gate(req)) return ESP_OK;
    bool conectado = wifi_esta_conectado();
    bool configuracion = !conectado || desde_ap(req);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_sendstr_chunk(req,
        "<!doctype html><html lang='es'><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>ESP32 Service Portal</title>");
    httpd_resp_sendstr_chunk(req, estilo);
    httpd_resp_sendstr_chunk(req, "<article><h2>Wi-Fi</h2><p>");
    if (conectado) {
        httpd_resp_sendstr_chunk(req,"Red: <strong>");
        escape_html(req,wifi_obtener_ssid());
        httpd_resp_sendstr_chunk(req,"</strong><br>IP: ");
        escape_html(req,wifi_obtener_ip());
    } else httpd_resp_sendstr_chunk(req,"Sin conexión");
    httpd_resp_sendstr_chunk(req,"</p><p>AP: ");
    httpd_resp_sendstr_chunk(req,wifi_ap_esta_activo() ? "activo" : "apagado");
    httpd_resp_sendstr_chunk(req,"</p><a class='action secondary' href='/monitor'>Monitor</a></article>");
    if (!configuracion) {
        httpd_resp_sendstr_chunk(req,"<article><h2>Cambiar Wi-Fi</h2>"
                                    "<form method='post' action='/otra-red'>");
        form_csrf(req);
        httpd_resp_sendstr_chunk(req,"<button type='submit'>Cambiar red</button></form></article>");
    } else {
        httpd_resp_sendstr_chunk(req,
            "<article id='nuevaIp' class='aviso listo' aria-live='polite' hidden>"
            "<a class='action' id='enlaceSta' href='#'>Abrir portal</a></article>"
            "<article><h2>Conectar Wi-Fi</h2><form id='buscar' method='post' action='/escanear'>");
        form_csrf(req);
        httpd_resp_sendstr_chunk(req,"<button class='secondary' type='submit'>Buscar redes</button></form>"
                                    "<form id='conexion' method='post' action='/configurar'>");
        form_csrf(req);
        httpd_resp_sendstr_chunk(req,"<label for='redes'>Red Wi-Fi (SSID)</label>");
        selector(req);
        httpd_resp_sendstr_chunk(req,"<label>Clave Wi-Fi</label>"
                                    "<input name='password' type='password' maxlength='63' autocomplete='off'>"
                                    "<button type='submit'>Conectar</button></form></article>");
    }
    httpd_resp_sendstr_chunk(req,
        "<small>ESP32ServicePortal v0.8.0</small></main>");
    if (configuracion) {
        httpd_resp_sendstr_chunk(req,
            "<script>const form=document.getElementById('buscar'),boton=form.querySelector('button'),"
            "redes=document.getElementById('redes'),conectar=document.querySelector('#conexion button');"
            "async function buscar(){if(boton.disabled)return;"
            "boton.disabled=redes.disabled=conectar.disabled=true;form.setAttribute('aria-busy','true');"
            "try{const body=new URLSearchParams(new FormData(form));body.set('lista','1');"
            "const r=await fetch(form.action,{method:'POST',body,cache:'no-store'});"
            "if(r.status===401){location.replace('/acceso');return;}if(!r.ok)return;"
            "const doc=new DOMParser().parseFromString(await r.text(),'text/html');"
            "const lista=doc.getElementById('redes');if(!lista||!lista.length)return;"
            "const previa=redes.value;redes.options.length=0;"
            "for(const o of lista.options)redes.add(new Option(o.text,o.value,false,o.value===previa));"
            "}catch(e){}finally{form.removeAttribute('aria-busy');boton.disabled=false;"
            "redes.disabled=conectar.disabled=!redes.length;}}"
            "form.onsubmit=e=>{e.preventDefault();buscar();};"
            "async function actualizar(){try{const r=await fetch('/estado',{cache:'no-store'});"
            "if(!r.ok)return;const d=await r.json();const n=document.getElementById('nuevaIp');"
            "n.hidden=!(d.connected&&d.ip&&location.hostname!==d.ip);if(!n.hidden){"
            "const a=document.getElementById('enlaceSta');a.href='http://'+d.ip+'/';"
            "a.textContent='Abrir portal · '+d.ip;}}catch(e){}}"
            "actualizar();buscar().then(()=>{if(!redes.length)setTimeout(buscar,1500);});setInterval(actualizar,2000);</script>");
    }
    httpd_resp_sendstr_chunk(req,"</body></html>");
    return httpd_resp_sendstr_chunk(req,NULL);
}
static esp_err_t estado(httpd_req_t *req) {
    if (!gate(req)) return ESP_OK;
    char json[128];
    snprintf(json,sizeof(json),"{\"connected\":%s,\"ap\":%s,\"ip\":\"%s\",\"error\":%s}",
        wifi_esta_conectado()?"true":"false", wifi_ap_esta_activo()?"true":"false",
        wifi_esta_conectado()?wifi_obtener_ip():"", error_conexion?"true":"false");
    httpd_resp_set_type(req,"application/json");
    return httpd_resp_sendstr(req,json);
}
static esp_err_t monitor_page(httpd_req_t *req) {
    if (!gate(req)) return ESP_OK;
    httpd_resp_set_type(req,"text/html; charset=utf-8");
    httpd_resp_sendstr_chunk(req,
        "<!doctype html><html lang='es'><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>Monitor web</title><style>body{margin:0;background:#f7f8fa;color:#1e293b;"
        "font:15px system-ui,sans-serif}main{max-width:800px;margin:30px auto;padding:0 15px}"
        "a{color:#71866B}pre{background:#17212b;color:#e2e8f0;padding:16px;min-height:300px;"
        "height:60vh;overflow:auto;white-space:pre-wrap;overflow-wrap:anywhere;"
        "font:13px/1.5 ui-monospace,monospace;border-radius:3px}"
        "button{border:1px solid #b8c2ce;background:#fff;padding:10px 12px;cursor:pointer}"
        "</style></head><body><main><h1>Monitor</h1>"
        "<a href='/'>Volver</a> <button id='limpiar'>Limpiar</button>"
        "<pre id='salida'></pre></main><script>const csrf='");
    httpd_resp_sendstr_chunk(req,portal_security_csrf_token());
    httpd_resp_sendstr_chunk(req,
        "';const out=document.getElementById('salida');"
        "async function leer(){try{const r=await fetch('/monitor/datos',{cache:'no-store'});"
        "if(!r.ok){out.textContent='No disponible';return;}"
        "const t=await r.text();const follow=out.scrollTop+out.clientHeight>=out.scrollHeight-30;"
        "if(out.textContent!==t){out.textContent=t;if(follow)out.scrollTop=out.scrollHeight;}"
        "}catch(e){}}document.getElementById('limpiar').onclick=async()=>{"
        "await fetch('/monitor/limpiar',{method:'POST',headers:{'X-Portal-CSRF':csrf}});leer();};"
        "leer();setInterval(leer,1000);</script></body></html>");
    return httpd_resp_sendstr_chunk(req,NULL);
}
static esp_err_t monitor_data(httpd_req_t *req) {
    if (!gate(req)) return ESP_OK;
    char data[4096]; portal_monitor_read(data,sizeof(data));
    httpd_resp_set_type(req,"text/plain; charset=utf-8");
    return httpd_resp_sendstr(req,data);
}
static esp_err_t monitor_clear(httpd_req_t *req) {
    if (!gate(req) || !portal_security_check_csrf(req,NULL)) return ESP_OK;
    portal_monitor_clear();
    return httpd_resp_sendstr(req,"");
}
static esp_err_t favicon(httpd_req_t *req) {
    httpd_resp_set_status(req,"204 No Content");
    return httpd_resp_send(req,NULL,0);
}
static esp_err_t configure(httpd_req_t *req) {
    if (!gate(req)) return ESP_OK;
    char body[513];
    if (!read_body(req,body,sizeof(body)) || !check_form_csrf(req,body)) return ESP_OK;
    char ssid[33]={0}, password[65]={0};
    bool ok = field(body,"ssid",ssid,sizeof(ssid)) &&
              field(body,"password",password,sizeof(password));
    memset(body,0,sizeof(body));
    if (!ok || !ssid[0]) {
        memset(password,0,sizeof(password));
        httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Red o clave no válidas"); return ESP_OK;
    }
    /* Enviar la página completa antes de que la radio pueda cambiar de canal. */
    httpd_resp_set_type(req,"text/html; charset=utf-8");
    esp_err_t response = httpd_resp_sendstr_chunk(req,
        "<!doctype html><html lang='es'><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>Conectando</title>");
    if (response == ESP_OK) response = httpd_resp_sendstr_chunk(req, estilo);
    if (response == ESP_OK) response = httpd_resp_sendstr_chunk(req,
        "<article class='aviso' id='estado' aria-live='polite'>"
        "<h2 id='mensaje'>Conectando...</h2>"
        "<p id='buscando'>Buscando conexión Wi-Fi.</p>"
        "<div id='destino'></div><p id='nota'>Conéctese a la red elegida.</p>"
        "<a class='action secondary' href='/'>Volver</a></article><script>"
        "const mensaje=document.getElementById('mensaje'),nota=document.getElementById('nota'),"
        "buscando=document.getElementById('buscando');"
        "async function comprobar(){const ctrl=window.AbortController?new AbortController():null;"
        "const plazo=ctrl?setTimeout(()=>ctrl.abort(),3000):null;"
        "try{const r=await fetch('/estado',{cache:'no-store',signal:ctrl?ctrl.signal:undefined});"
        "if(r.redirected){location.replace('/acceso');return;}"
        "if(r.ok){const d=await r.json();"
        "if(d.error){mensaje.textContent='No se pudo conectar';buscando.hidden=nota.hidden=true;return;}"
        "if(d.connected&&d.ip){mensaje.textContent='Wi-Fi conectada';buscando.hidden=true;"
        "document.getElementById('estado').classList.add('listo');"
        "const a=document.createElement('a');a.className='action';a.href='http://'+d.ip+'/';"
        "a.textContent='Abrir portal · '+d.ip;document.getElementById('destino').appendChild(a);"
        "nota.textContent='Abra desde su red Wi-Fi.';return;}}"
        "}catch(e){}finally{clearTimeout(plazo);}setTimeout(comprobar,1000);}comprobar();"
        "</script></main></body></html>");
    if (response == ESP_OK) response = httpd_resp_sendstr_chunk(req,NULL);
    if (response == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(300));
        esp_err_t e = conectar_wifi_sta(ssid,password);
        error_conexion = e != ESP_OK && e != ESP_ERR_WIFI_CONN;
    }
    memset(password,0,sizeof(password));
    return response;
}
static void entrar_config_task(void *arg) {
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(900));
    esp_err_t e = wifi_entrar_modo_configuracion();
    if (e != ESP_OK) ESP_LOGE(TAG,"Modo AP: %s",esp_err_to_name(e));
    vTaskDelete(NULL);
}
static esp_err_t otra_red(httpd_req_t *req) {
    if (!gate(req)) return ESP_OK;
    char body[96];
    if (!read_body(req,body,sizeof(body)) || !check_form_csrf(req,body)) return ESP_OK;
    if (!wifi_esta_conectado()) {
        httpd_resp_send_err(req,HTTPD_403_FORBIDDEN,"Wi-Fi no conectada"); return ESP_OK;
    }
    httpd_resp_set_type(req,"text/html; charset=utf-8");
    httpd_resp_sendstr_chunk(req,
        "<!doctype html><html lang='es'><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>Cambiar red</title>");
    httpd_resp_sendstr_chunk(req, estilo);
    httpd_resp_sendstr_chunk(req,"<article class='aviso'><h2>Cambiar red</h2><p>Conéctese a: <strong>");
    escape_html(req,wifi_obtener_ap_nombre());
    httpd_resp_sendstr_chunk(req,"</strong></p><p>Abra <a href='http://192.168.4.1/'>http://192.168.4.1</a> y use la clave del AP.</p>"
                                   "<p>El AP se apaga automáticamente si vence el tiempo.</p>"
                                   "</article></main></body></html>");
    esp_err_t response = httpd_resp_sendstr_chunk(req,NULL);
    if (response == ESP_OK && xTaskCreate(entrar_config_task,"portal_config",3072,NULL,5,NULL) != pdPASS)
        ESP_LOGE(TAG,"No se pudo iniciar modo configuracion");
    return response;
}
static esp_err_t rescan(httpd_req_t *req) {
    if (!gate(req)) return ESP_OK;
    char body[96];
    if (!read_body(req,body,sizeof(body)) || !check_form_csrf(req,body)) return ESP_OK;
    escanear_redes_wifi();
    char lista[2];
    if (field(body,"lista",lista,sizeof(lista)) && lista[0] == '1') {
        httpd_resp_set_type(req,"text/html; charset=utf-8");
        selector(req);
        return httpd_resp_sendstr_chunk(req,NULL);
    }
    httpd_resp_set_status(req,"303 See Other");
    httpd_resp_set_hdr(req,"Location","/");
    return httpd_resp_send(req,NULL,0);
}
void iniciar_dashboard(void) {
    portal_security_begin();
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.max_uri_handlers = 14;
    ESP_ERROR_CHECK(httpd_start(&server,&cfg));
    httpd_uri_t routes[] = {
        {.uri="/",.method=HTTP_GET,.handler=home},
        {.uri="/acceso",.method=HTTP_GET,.handler=access_page},
        {.uri="/acceso",.method=HTTP_POST,.handler=access_login},
        {.uri="/estado",.method=HTTP_GET,.handler=estado},
        {.uri="/favicon.ico",.method=HTTP_GET,.handler=favicon},
        {.uri="/configurar",.method=HTTP_POST,.handler=configure},
        {.uri="/escanear",.method=HTTP_POST,.handler=rescan},
        {.uri="/otra-red",.method=HTTP_POST,.handler=otra_red},
        {.uri="/monitor",.method=HTTP_GET,.handler=monitor_page},
        {.uri="/monitor/datos",.method=HTTP_GET,.handler=monitor_data},
        {.uri="/monitor/limpiar",.method=HTTP_POST,.handler=monitor_clear}
    };
    for (size_t i=0;i<sizeof(routes)/sizeof(routes[0]);++i)
        ESP_ERROR_CHECK(httpd_register_uri_handler(server,&routes[i]));
    ESP_LOGI(TAG,"Portal HTTP iniciado con clave de acceso");
}
