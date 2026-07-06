#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
#include "lvgl.h"
#include "ui.h"
#include "wifi_manager.h"
#include "log.h"

// ============================ Estado interno ============================
#define WIFI_MAX_NET       30      // maximo de redes listadas
#define WIFI_CONNECT_TMO   15000   // timeout de conexao (ms)
#define WIFI_RECONNECT_MS  10000   // intervalo entre tentativas de reconexao

static Preferences prefs;

static String saved_ssid;
static String saved_pass;

static bool   scanning = false;
static String net_ssid[WIFI_MAX_NET];
static int    net_rssi[WIFI_MAX_NET];
static int    net_count = 0;

static char   pending_ssid[33] = {0};
static String pending_pass;
static bool   connecting = false;
static uint32_t connect_start = 0;
static uint32_t last_reconnect = 0;

// Objetos do dialogo de senha (criados na top layer do LVGL)
static lv_obj_t *pwd_modal    = NULL;
static lv_obj_t *pwd_ta       = NULL;
static lv_obj_t *pwd_status   = NULL;
static lv_obj_t *pwd_eye_icon = NULL;   // icone do botao mostrar/ocultar senha
static bool      pwd_visible  = false;  // estado atual (texto plano x oculto)

// Dialogo de confirmacao (ex.: "Esquecer rede?")
static lv_obj_t *confirm_modal = NULL;

// Converte RSSI (dBm) em qualidade aproximada de 0 a 100%.
static int wifi_rssi_to_quality(int rssi)
{
    if (rssi <= -100) return 0;
    if (rssi >= -50)  return 100;
    return 2 * (rssi + 100);
}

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
// Handler de eventos do WiFi: imprime o motivo real da desconexao para
// diagnostico (senha errada, AP nao encontrado, sinal fraco, etc.).
static void wifi_event_cb(WiFiEvent_t event, WiFiEventInfo_t info)
{
    switch (event) {
        case ARDUINO_EVENT_WIFI_STA_CONNECTED:
            LOGI("WIFI", "associado ao AP");
            break;
        case ARDUINO_EVENT_WIFI_STA_GOT_IP:
            LOGI("WIFI", "GOT_IP %s", WiFi.localIP().toString().c_str());
            break;
        case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
            // motivo=2/15 normalmente senha errada; 201 = AP nao encontrado
            LOGE("WIFI", "DESCONECTADO motivo=%d",
                 info.wifi_sta_disconnected.reason);
            break;
        default:
            break;
    }
}

static void wifi_try_connect(const char *ssid, const char *pass)
{
    LOGI("WIFI", "conectando a '%s' (senha %d chars)...", ssid, (int)strlen(pass));
    WiFi.disconnect();       // limpa qualquer tentativa anterior antes de comecar
    delay(100);
    WiFi.begin(ssid, pass);
    // Reduz a potencia de TX para evitar brownout no handshake (classico em
    // placas LilyGo alimentadas por USB fraco). Precisa ser apos WiFi.begin.
    WiFi.setTxPower(WIFI_POWER_8_5dBm);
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
        pwd_modal    = NULL;
        pwd_ta       = NULL;
        pwd_status   = NULL;
        pwd_eye_icon = NULL;
    }
}

// Alterna entre senha oculta e texto plano, trocando o icone do botao.
static void pwd_eye_cb(lv_event_t *e)
{
    if (pwd_ta == NULL) {
        return;
    }
    pwd_visible = !pwd_visible;
    lv_textarea_set_password_mode(pwd_ta, !pwd_visible);
    if (pwd_eye_icon) {
        lv_label_set_text(pwd_eye_icon, pwd_visible ? LV_SYMBOL_EYE_CLOSE : LV_SYMBOL_EYE_OPEN);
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
    lv_obj_set_size(box, 300, LV_SIZE_CONTENT);
    lv_obj_align(box, LV_ALIGN_TOP_MID, 0, 60);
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

    pwd_visible = false;
    pwd_ta = lv_textarea_create(box);
    lv_textarea_set_one_line(pwd_ta, true);
    lv_textarea_set_password_mode(pwd_ta, true);
    lv_textarea_set_placeholder_text(pwd_ta, "Senha");
    lv_obj_set_width(pwd_ta, lv_pct(100));
    lv_obj_set_style_radius(pwd_ta, 18, 0);
    lv_obj_set_style_pad_right(pwd_ta, 50, 0);   // espaco para o botao "olho"

    // Botao dentro do input para mostrar/ocultar a senha em texto plain
    lv_obj_t *eye = lv_button_create(pwd_ta);
    lv_obj_set_size(eye, 40, 40);
    lv_obj_align(eye, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_flag(eye, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_style_radius(eye, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_all(eye, 0, 0);
    pwd_eye_icon = lv_label_create(eye);
    lv_label_set_text(pwd_eye_icon, LV_SYMBOL_EYE_OPEN);
    lv_obj_center(pwd_eye_icon);
    lv_obj_add_event_cb(eye, pwd_eye_cb, LV_EVENT_CLICKED, NULL);

    pwd_status = lv_label_create(box);
    lv_label_set_text(pwd_status, "");
    lv_obj_set_style_text_align(pwd_status, LV_TEXT_ALIGN_CENTER, 0);

    // Teclado (filho do modal para ser removido junto). Estreitado e recuado
    // do fundo para caber dentro da area circular (tela full circle 480x480),
    // evitando que os cantos inferiores sejam cortados.
    lv_obj_t *kb = lv_keyboard_create(pwd_modal);
    lv_keyboard_set_textarea(kb, pwd_ta);
    lv_obj_set_size(kb, 350, 170);
    lv_obj_align(kb, LV_ALIGN_CENTER, 0, 75);
    lv_obj_set_style_radius(kb, 20, 0);
    lv_obj_set_style_pad_all(kb, 6, 0);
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

static void wifi_populate_list();   // forward declaration

// ---- Dialogo "Esquecer rede" (toque longo em um item da lista) ----
static void confirm_close()
{
    if (confirm_modal) {
        lv_obj_del(confirm_modal);
        confirm_modal = NULL;
    }
}

static void forget_no_cb(lv_event_t *e)
{
    confirm_close();
}

static void forget_yes_cb(lv_event_t *e)
{
    wifi_forget();
    confirm_close();
    wifi_populate_list();   // atualiza a lista apos esquecer
}

static void confirm_show_forget(const char *ssid)
{
    confirm_close();

    lv_obj_t *top = lv_layer_top();
    lv_obj_remove_flag(top, LV_OBJ_FLAG_HIDDEN);

    confirm_modal = lv_obj_create(top);
    lv_obj_set_size(confirm_modal, lv_pct(100), lv_pct(100));
    lv_obj_center(confirm_modal);
    lv_obj_set_style_bg_color(confirm_modal, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(confirm_modal, LV_OPA_70, 0);
    lv_obj_set_style_border_width(confirm_modal, 0, 0);
    lv_obj_set_style_radius(confirm_modal, 0, 0);
    lv_obj_remove_flag(confirm_modal, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *box = lv_obj_create(confirm_modal);
    lv_obj_set_size(box, 300, LV_SIZE_CONTENT);
    lv_obj_center(box);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(box, 20, 0);
    lv_obj_set_style_pad_row(box, 18, 0);
    lv_obj_set_style_radius(box, 28, 0);

    lv_obj_t *msg = lv_label_create(box);
    lv_label_set_text_fmt(msg, "Esquecer a rede\n\"%s\"?", ssid);
    lv_obj_set_width(msg, lv_pct(100));
    lv_label_set_long_mode(msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(msg, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *row = lv_obj_create(box);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *no = lv_button_create(row);
    lv_obj_set_size(no, 115, 52);
    lv_obj_set_style_radius(no, LV_RADIUS_CIRCLE, 0);
    lv_obj_t *no_lbl = lv_label_create(no);
    lv_label_set_text(no_lbl, "Cancelar");
    lv_obj_center(no_lbl);
    lv_obj_add_event_cb(no, forget_no_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *yes = lv_button_create(row);
    lv_obj_set_size(yes, 115, 52);
    lv_obj_set_style_radius(yes, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(yes, lv_palette_main(LV_PALETTE_RED), 0);
    lv_obj_t *yes_lbl = lv_label_create(yes);
    lv_label_set_text(yes_lbl, "Esquecer");
    lv_obj_center(yes_lbl);
    lv_obj_add_event_cb(yes, forget_yes_cb, LV_EVENT_CLICKED, NULL);
}

static void net_long_pressed_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= net_count) {
        return;
    }
    confirm_show_forget(net_ssid[idx].c_str());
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
        lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_SPACE_BETWEEN,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_hor(btn, 18, 0);

        // Nome da rede (esquerda), com reticencias se for longo
        lv_obj_t *name = lv_label_create(btn);
        lv_label_set_text(name, net_ssid[i].c_str());
        lv_obj_set_width(name, 170);
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);

        // Intensidade de sinal (direita): icone WiFi + qualidade em %
        lv_obj_t *sig = lv_label_create(btn);
        lv_label_set_text_fmt(sig, LV_SYMBOL_WIFI " %d%%", wifi_rssi_to_quality(net_rssi[i]));

        // Toque curto = conectar; toque longo = esquecer rede. Usamos
        // SHORT_CLICKED para que o toque longo nao dispare a conexao tambem.
        lv_obj_add_event_cb(btn, net_clicked_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)i);
        lv_obj_add_event_cb(btn, net_long_pressed_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);
    }
}

// ============================ API publica ============================
void wifi_begin(void)
{
    WiFi.mode(WIFI_STA);
    WiFi.persistent(false);      // gerenciamos as credenciais via Preferences
    WiFi.setAutoReconnect(true);
    WiFi.setSleep(false);        // desliga modem-sleep: handshake mais estavel
    // Varredura completa + escolha do AP mais forte (ajuda em mesh/band-steering,
    // causas comuns de AUTH_EXPIRE quando ha varios APs com o mesmo SSID).
    WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
    WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
    WiFi.onEvent(wifi_event_cb);

    wifi_load_credentials();
    if (saved_ssid.length() > 0) {
        wifi_try_connect(saved_ssid.c_str(), saved_pass.c_str());
    }
}

void wifi_forget(void)
{
    connecting = false;
    saved_ssid = "";
    saved_pass = "";
    prefs.begin("wifi", false);
    prefs.clear();
    prefs.end();
    WiFi.disconnect(true);   // desconecta e desliga o radio (limpa config interna)
    LOGW("WIFI", "credenciais apagadas (forget)");
}

void wifi_start_scan(void)
{
    if (scanning) {
        return;
    }
    WiFi.scanDelete();
    WiFi.scanNetworks(true /* async */, false /* nao mostra redes ocultas */);
    scanning = true;
    LOGI("WIFI", "varredura iniciada");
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
                net_rssi[i] = WiFi.RSSI(i);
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
            LOGI("WIFI", "conectado a '%s' (IP %s)",
                 pending_ssid, WiFi.localIP().toString().c_str());
            if (pwd_status) {
                lv_label_set_text(pwd_status, "Conectado!");
            }
            pwd_modal_close();
        } else if (millis() - connect_start > WIFI_CONNECT_TMO) {
            connecting = false;
            LOGE("WIFI", "falha ao conectar (timeout %d ms)", WIFI_CONNECT_TMO);
            if (pwd_status) {
                lv_label_set_text(pwd_status, "Falha ao conectar");
            }
        }
    }

    // ---- Reconexao automatica ----
    if (!connecting && saved_ssid.length() > 0 && WiFi.status() != WL_CONNECTED) {
        if (millis() - last_reconnect > WIFI_RECONNECT_MS) {
            last_reconnect = millis();
            LOGW("WIFI", "tentando reconectar a '%s'...", saved_ssid.c_str());
            WiFi.begin(saved_ssid.c_str(), saved_pass.c_str());
        }
    }
}
