#ifndef HK_CONFIG_H
#define HK_CONFIG_H

#include "hk_bridge.h"

#define HK_CFG_FILE "config.ini"

static char g_cfg_skin_key[256];
static bool g_cfg_loaded = false;

static void hk_cfg_load(void) {
    g_cfg_skin_key[0] = 0;
    if (!g_api || !g_api->data_read || !g_api->asset_free) {
        g_cfg_loaded = true;
        return;
    }
    void *buf = NULL;
    int len = 0;
    if (g_api->data_read(g_api, HK_CFG_FILE, &buf, &len, 1024) == 0 && buf && len > 0) {
        char tmp[1025];
        int copy = len < 1024 ? len : 1024;
        memcpy(tmp, buf, (size_t)copy);
        tmp[copy] = 0;
        char *line = tmp;
        while (*line) {
            char *nl = strpbrk(line, "\r\n");
            if (nl) *nl = 0;
            if (strncmp(line, "skin_key=", 9) == 0) {
                snprintf(g_cfg_skin_key, sizeof(g_cfg_skin_key), "%s", line + 9);
                break;
            }
            if (!nl) break;
            line = nl + 1;
            while (*line == '\r' || *line == '\n') line++;
        }
        hk_log(HK_LOG_INFO, "[housekeeper-skins] loaded config skin_key='%s'", g_cfg_skin_key);
    } else {
        hk_log(HK_LOG_INFO, "[housekeeper-skins] no existing config at data/%s", HK_CFG_FILE);
    }
    if (buf) g_api->asset_free(buf);
    g_cfg_loaded = true;
}

static void hk_cfg_save(const char *skin_key) {
    if (skin_key && skin_key[0]) {
        snprintf(g_cfg_skin_key, sizeof(g_cfg_skin_key), "%s", skin_key);
    } else {
        g_cfg_skin_key[0] = 0;
    }
    g_cfg_loaded = true;
    if (!g_api || !g_api->data_write) return;
    char out[320];
    int n = snprintf(out, sizeof(out), "[Housekeeper]\r\nskin_key=%s\r\n", g_cfg_skin_key);
    if (n > 0) {
        int rc = g_api->data_write(g_api, HK_CFG_FILE, out, n);
        hk_log(rc == 0 ? HK_LOG_INFO : HK_LOG_WARN,
               "[housekeeper-skins] saved config rc=%d skin_key='%s'", rc, g_cfg_skin_key);
    }
}

#endif
