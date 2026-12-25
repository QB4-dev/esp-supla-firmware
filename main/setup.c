/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "webserver.h"
#include <stdio.h>
#include <string.h>
#include <esp_system.h>
#include <esp_wifi.h>
#ifndef CONFIG_IDF_TARGET_ESP8266
#include <esp_mac.h>
#endif

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    c |= 32;
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static bool decode(char *s)
{
    char *out = s;
    while (*s) {
        if (*s == '%') {
            int hi = hex_digit(*++s);
            if (hi < 0)
                return false;
            int lo = hex_digit(*++s);
            if (lo < 0 || !(hi | lo))
                return false;
            *out++ = (hi << 4) | lo;
        } else {
            *out++ = *s == '+' ? ' ' : *s;
        }
        s++;
    }
    *out = 0;
    return true;
}

static esp_err_t save_setup(httpd_req_t *req, wifi_config_t *wifi, struct supla_config *cfg,
                            bool *restart)
{
    // Allow three bytes per URL-encoded byte plus field names and separators.
    char body[3 * (sizeof(wifi->sta.ssid) + sizeof(wifi->sta.password) + sizeof(cfg->server) +
                   sizeof(cfg->email)) +
              64];
    if (!req->content_len || req->content_len >= sizeof(body))
        return ESP_ERR_INVALID_ARG;
    for (size_t pos = 0; pos < req->content_len;) {
        int n = httpd_req_recv(req, body + pos, req->content_len - pos);
        if (n <= 0)
            return ESP_FAIL;
        pos += n;
    }
    body[req->content_len] = 0;
    if (memchr(body, 0, req->content_len))
        return ESP_ERR_INVALID_ARG;

    char *sid = NULL, *wpw = NULL, *svr = NULL, *eml = NULL;
    char *rest = body, *key;
    while ((key = strsep(&rest, "&"))) {
        char *value = strchr(key, '=');
        if (!value)
            return ESP_ERR_INVALID_ARG;
        *value++ = 0;
        if (!decode(value))
            return ESP_ERR_INVALID_ARG;
        if (!strcmp(key, "sid"))
            sid = value;
        else if (!strcmp(key, "wpw"))
            wpw = value;
        else if (!strcmp(key, "svr"))
            svr = value;
        else if (!strcmp(key, "eml"))
            eml = value;
        else if (!strcmp(key, "rbt"))
            *restart = !strcmp(value, "1") || !strcmp(value, "2");
    }
    if (!sid || !wpw || !svr || !eml || !*sid || !*svr || !*eml ||
        strlen(sid) > sizeof(wifi->sta.ssid) || strlen(wpw) > sizeof(wifi->sta.password) ||
        strlen(svr) >= sizeof(cfg->server) || strlen(eml) >= sizeof(cfg->email))
        return ESP_ERR_INVALID_ARG;

    // A blank password retains the key only for the same network.
    if (*wpw || strncmp((char *)wifi->sta.ssid, sid, sizeof(wifi->sta.ssid))) {
        memset(wifi->sta.password, 0, sizeof(wifi->sta.password));
        memcpy(wifi->sta.password, wpw, strlen(wpw));
    }
    memset(wifi->sta.ssid, 0, sizeof(wifi->sta.ssid));
    memcpy(wifi->sta.ssid, sid, strlen(sid));
    strcpy(cfg->server, svr);
    strcpy(cfg->email, eml);

    if (esp_wifi_set_config(ESP_IF_WIFI_STA, wifi) != ESP_OK ||
        supla_esp_nvs_config_write(cfg) != ESP_OK ||
        supla_dev_set_config(req->user_ctx, cfg) != SUPLA_RESULT_TRUE)
        return ESP_FAIL;
    return ESP_OK;
}

static void escape(char *out, const char *s, size_t len)
{
    for (size_t i = 0; i < len && s[i]; i++) {
        const char *entity = s[i] == '&' ? "&amp;" :
                             s[i] == '"' ? "&quot;" :
                             s[i] == '<' ? "&lt;" :
                                           NULL;
        if (entity) {
            strcpy(out, entity);
            out += strlen(entity);
        } else {
            *out++ = s[i];
        }
    }
    *out = 0;
}

static esp_err_t send_setup(httpd_req_t *req, const wifi_config_t *wifi,
                            const struct supla_config *cfg)
{
    // Android parses the immediate sibling of h1 and the literal <br> separators.
    static const char page[] =
        "<!doctype html><meta charset=utf-8><meta name=viewport content=\"width=device-width,initial-scale=1\">"
        "<title>SUPLA</title><link rel=stylesheet href=/supla.css>"
        "<nav class=navbar><a class=logo href=/>%s</a>"
        "<input class=menu-btn type=checkbox id=menu aria-label=Menu>"
        "<label class=menu-icon for=menu><span class=navicon></span></label>"
        "<ul class=menu><li><a href=/index.html#board>Config</a>"
        "<li><a href=/index.html#firmware>Firmware</a></ul></nav>"
        "<main>"
        "<h1 hidden>%s</h1><small>LAST STATE: %s<br>Firmware: %s<br>GUID: %s<br>MAC: " MACSTR
        "</small>"
        "%s<form method=post>"
        "<label>Wi-Fi SSID<input name=sid value=\"%s\" required></label>"
        "<label>Password<input name=wpw type=password></label>"
        "<label>SUPLA server<input name=svr value=\"%s\" required></label>"
        "<label>Email<input name=eml value=\"%s\" required></label>"
        "<button>Save</button> <button name=rbt value=1>Save &amp; restart</button></form>"
        "</main>";

    supla_dev_t      *dev = req->user_ctx;
    supla_dev_state_t state;
    char              name[SUPLA_DEVICE_NAME_MAXSIZE], version[SUPLA_SOFTVER_MAXSIZE];
    char              guid[SUPLA_GUID_HEXSIZE];
    uint8_t           mac[6];
    supla_dev_get_name(dev, name, sizeof(name));
    supla_dev_get_software_version(dev, version, sizeof(version));
    supla_dev_get_state(dev, &state);
    if (esp_efuse_mac_get_default(mac) != ESP_OK)
        return ESP_FAIL;
    for (size_t i = 0; i < sizeof(cfg->guid); i++)
        snprintf(guid + 2 * i, 3, "%02X", (unsigned char)cfg->guid[i]);

    char sid[6 * sizeof(wifi->sta.ssid) + 1], svr[6 * sizeof(cfg->server) + 1],
        eml[6 * sizeof(cfg->email) + 1];
    escape(sid, (const char *)wifi->sta.ssid, sizeof(wifi->sta.ssid));
    escape(svr, cfg->server, sizeof(cfg->server));
    escape(eml, cfg->email, sizeof(cfg->email));
    char html[sizeof(page) + 2 * sizeof(name) + sizeof(version) + sizeof(sid) + sizeof(svr) +
              sizeof(eml) + 128];
    int  n = snprintf(html, sizeof(html), page, name, name, supla_dev_state_str(state), version,
                      guid, MAC2STR(mac), req->method == HTTP_POST ? "<p id=msg>Data saved</p>" : "",
                      sid, svr, eml);
    if (n < 0 || (size_t)n >= sizeof(html))
        return ESP_FAIL;
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, html, n);
}

esp_err_t setup_handler(httpd_req_t *req)
{
    wifi_config_t       wifi = { 0 };
    struct supla_config cfg;
    bool                restart = false;
    esp_err_t           rc = esp_wifi_get_config(ESP_IF_WIFI_STA, &wifi);
    if (rc == ESP_OK) {
        supla_dev_get_config(req->user_ctx, &cfg);
        if (req->method == HTTP_POST)
            rc = save_setup(req, &wifi, &cfg, &restart);
    }
    if (rc != ESP_OK) {
        httpd_resp_set_status(req, rc == ESP_ERR_INVALID_ARG ? HTTPD_400 : HTTPD_500);
        httpd_resp_send(req, "Setup failed", -1);
        return ESP_FAIL;
    }
    rc = send_setup(req, &wifi, &cfg);
    if (restart && rc == ESP_OK)
        esp_restart();
    return rc;
}
