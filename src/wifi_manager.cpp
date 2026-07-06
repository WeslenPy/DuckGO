#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
#include "lvgl.h"
#include "ui.h"
#include "wifi_manager.h"

// ============================ Estado interno ============================
#define WIFI_MAX_NET       30      // maximo de redes listadas
#define WIFI_CONNECT_TMO   15000   // timeout de conexao (ms)
#define WIFI_RECONNECT_MS  10000   // intervalo entre tentativas de reconexao

static Preferences prefs;

static String saved_ssid;
static String saved_pass;

static bool   scanning = false;
static String net_ssid[WIFI_MAX_NET];
static int    net_count = 0;

static char   pending_ssid[33] = {0};
static String pending_pass;
static bool   connecting = false;
static uint32_t connect_start = 0;
static uint32_t last_reconnect = 0;

// Objetos do dialogo de senha (criados na top layer do LVGL)
static lv_obj_t *pwd_modal  = NULL;
static lv_obj_t *pwd_ta     = NULL;
static lv_obj_t *pwd_status = NULL;

// ============================ Persistencia ============================
static void wifi_load_credentials()
{
    prefs.begin("wifi", true);
    saved_ssid = prefs.getString("ssid", "");
    saved_pass = prefs.getString("pass", "");
    prefs.end();
}

static void wifi_save_credentials(const char *ssid, const char *pass)
{
    prefs.begin("wifi", false);
    prefs.putString("ssid", ssid);
    prefs.putString("pass", pass);
    prefs.end();
    saved_ssid = ssid;
    saved_pass = pass;
}

// ============================ Conexao ============================
static void wifi_try_connect(const char *ssid, const char *pass)
{
    Serial.printf("WiFi: conectando a '%s'...\n", ssid);
    WiFi.begin(ssid, pass);
    connecting = true;
    connect_start = millis();
}

bool wifi_is_connected(void)
{
    return WiFi.status() == WL_CONNECTED;
}

// ============================ Dialogo de senha ============================
static void pwd_modal_close()
{
    if (pwd_modal) {
        lv_obj_del(pwd_modal);
        pwd_modal  = NULL;
        pwd_ta     = NULL;
        pwd_status = NULL;
    }
}

static void kb_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY) {
        // Usuario confirmou a senha -> tenta conectar
        pending_pass = String(lv_textarea_get_text(pwd_ta));
        if (pwd_status) {
            lv_label_set_text(pwd_status, "Conectando...");
        }
        wifi_try_connect(pending_ssid, pending_pass.c_str());
    } else if (code == LV_EVENT_CANCEL) {
        pwd_modal_close();
    }
}

static void pwd_show_dialog()
{
    pwd_modal_close();

    lv_obj_t *top = lv_layer_top();
    lv_obj_remove_flag(top, LV_OBJ_FLAG_HIDDEN);

    // Fundo escurecido que ocupa a tela toda
    pwd_modal = lv_obj_create(top);
    lv_obj_set_size(pwd_modal, lv_pct(100), lv_pct(100));
    lv_obj_center(pwd_modal);
    lv_obj_set_style_bg_color(pwd_modal, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(pwd_modal, LV_OPA_70, 0);
    lv_obj_set_style_border_width(pwd_modal, 0, 0);
    lv_obj_set_style_radius(pwd_modal, 0, 0);
    lv_obj_remove_flag(pwd_modal, LV_OBJ_FLAG_SCROLLABLE);

    // Caixa com titulo, campo de senha e status. Posicionada no terco superior
    // (dentro da area circular segura) para deixar o teclado embaixo.
    lv_obj_t *box = lv_obj_create(pwd_modal);
    lv_obj_set_size(box, 320, LV_SIZE_CONTENT);
    lv_obj_align(box, LV_ALIGN_TOP_MID, 0, 70);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(box, 18, 0);
    lv_obj_set_style_pad_row(box, 12, 0);
    lv_obj_set_style_radius(box, 28, 0);   // cantos bem arredondados combinam com a tela redonda

    lv_obj_t *title = lv_label_create(box);
    lv_label_set_text_fmt(title, "Rede: %s", pending_ssid);
    lv_obj_set_width(title, lv_pct(100));
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);

    pwd_ta = lv_textarea_create(box);
    lv_textarea_set_one_line(pwd_ta, true);
    lv_textarea_set_password_mode(pwd_ta, true);
    lv_textarea_set_placeholder_text(pwd_ta, "Senha");
    lv_obj_set_width(pwd_ta, lv_pct(100));
    lv_obj_set_style_radius(pwd_ta, 18, 0);

    pwd_status = lv_label_create(box);
    lv_label_set_text(pwd_status, "");
    lv_obj_set_style_text_align(pwd_status, LV_TEXT_ALIGN_CENTER, 0);

    // Teclado (filho do modal para ser removido junto)
    lv_obj_t *kb = lv_keyboard_create(pwd_modal);
    lv_keyboard_set_textarea(kb, pwd_ta);
    lv_obj_add_event_cb(kb, kb_event_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(kb, kb_event_cb, LV_EVENT_CANCEL, NULL);
}

// ============================ Lista de redes ============================
static void net_clicked_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= net_count) {
        return;
    }
    strncpy(pending_ssid, net_ssid[idx].c_str(), sizeof(pending_ssid) - 1);
    pending_ssid[sizeof(pending_ssid) - 1] = '\0';
    pwd_show_dialog();
}

static void wifi_populate_list()
{
    if (ui_WIFIBoxListContainer == NULL) {
        return;
    }

    lv_obj_clean(ui_WIFIBoxListContainer);

    // Lista vertical rolavel, centralizada. O padding vertical grande mantem os
    // primeiros/ultimos itens dentro da area circular (tela full circle 480x480).
    lv_obj_set_flex_flow(ui_WIFIBoxListContainer, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(ui_WIFIBoxListContainer, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(ui_WIFIBoxListContainer, LV_DIR_VER);
    lv_obj_set_scroll_snap_y(ui_WIFIBoxListContainer, LV_SCROLL_SNAP_CENTER);
    lv_obj_add_flag(ui_WIFIBoxListContainer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(ui_WIFIBoxListContainer, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_top(ui_WIFIBoxListContainer, 95, 0);
    lv_obj_set_style_pad_bottom(ui_WIFIBoxListContainer, 95, 0);
    lv_obj_set_style_pad_row(ui_WIFIBoxListContainer, 12, 0);

    if (net_count == 0) {
        lv_obj_t *lbl = lv_label_create(ui_WIFIBoxListContainer);
        lv_label_set_text(lbl, "Nenhuma rede encontrada");
        lv_obj_add_flag(lbl, LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_center(lbl);
        return;
    }

    for (int i = 0; i < net_count; i++) {
        // Botao em formato "pilula", estreito e centralizado (seguro no circulo)
        lv_obj_t *btn = lv_button_create(ui_WIFIBoxListContainer);
        lv_obj_set_size(btn, 300, 62);
        lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);

        lv_obj_t *lbl = lv_label_create(btn);
        lv_label_set_text(lbl, net_ssid[i].c_str());
        lv_obj_set_width(lbl, lv_pct(85));
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(lbl);

        lv_obj_add_event_cb(btn, net_clicked_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
}

// ============================ API publica ============================
void wifi_begin(void)
{
    WiFi.mode(WIFI_STA);
    WiFi.persistent(false);      // gerenciamos as credenciais via Preferences
    WiFi.setAutoReconnect(true);

    wifi_load_credentials();
    if (saved_ssid.length() > 0) {
        wifi_try_connect(saved_ssid.c_str(), saved_pass.c_str());
    }
}

void wifi_start_scan(void)
{
    if (scanning) {
        return;
    }
    WiFi.scanDelete();
    WiFi.scanNetworks(true /* async */, false /* nao mostra redes ocultas */);
    scanning = true;
    Serial.println("WiFi: varredura iniciada");
}

void wifi_loop(void)
{
    // ---- Resultado da varredura ----
    if (scanning) {
        int n = WiFi.scanComplete();
        if (n >= 0) {
            net_count = (n > WIFI_MAX_NET) ? WIFI_MAX_NET : n;
            for (int i = 0; i < net_count; i++) {
                net_ssid[i] = WiFi.SSID(i);
            }
            WiFi.scanDelete();
            scanning = false;

            wifi_populate_list();

            // So navega se o usuario ainda estiver na tela de busca
            if (lv_screen_active() == ui_WIFIListenerScreen) {
                lv_screen_load_anim(ui_WIFILoadedScreen, LV_SCR_LOAD_ANIM_FADE_ON, 400, 0, false);
            }
        } else if (n == WIFI_SCAN_FAILED) {
            scanning = false;
        }
    }

    // ---- Acompanhamento da tentativa de conexao ----
    if (connecting) {
        if (WiFi.status() == WL_CONNECTED) {
            connecting = false;
            wifi_save_credentials(pending_ssid, pending_pass.c_str());
            Serial.printf("WiFi: conectado a '%s' (IP %s)\n",
                          pending_ssid, WiFi.localIP().toString().c_str());
            if (pwd_status) {
                lv_label_set_text(pwd_status, "Conectado!");
            }
            pwd_modal_close();
        } else if (millis() - connect_start > WIFI_CONNECT_TMO) {
            connecting = false;
            Serial.println("WiFi: falha ao conectar");
            if (pwd_status) {
                lv_label_set_text(pwd_status, "Falha ao conectar");
            }
        }
    }

    // ---- Reconexao automatica ----
    if (!connecting && saved_ssid.length() > 0 && WiFi.status() != WL_CONNECTED) {
        if (millis() - last_reconnect > WIFI_RECONNECT_MS) {
            last_reconnect = millis();
            Serial.println("WiFi: tentando reconectar...");
            WiFi.begin(saved_ssid.c_str(), saved_pass.c_str());
        }
    }
}
