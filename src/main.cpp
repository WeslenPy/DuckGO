#include <Arduino.h>
#include <LilyGo_RGBPanel.h>
#include <FS.h>
#include <SD_MMC.h>
#include "lvgl.h"
#include "ui.h"
#include "wifi_manager.h"
#include "log.h"

static LilyGo_RGBPanel panel;

// Buffers de renderizacao do LVGL (alocados na PSRAM)
static lv_color_t *lv_buf1 = NULL;
static lv_color_t *lv_buf2 = NULL;

// Envia a area renderizada para o painel RGB
static void disp_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    panel.pushColors(area->x1, area->y1, area->x2 + 1, area->y2 + 1, (uint16_t *)px_map);
    lv_display_flush_ready(disp);
}

// Leitura do touchscreen
static void touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    int16_t x = 0, y = 0;
    if (panel.getPoint(&x, &y, 1)) {
        data->point.x = x;
        data->point.y = y;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

// ===================== Player de GIFs (le do SD /gifs) =====================
// Pasta no cartao SD onde ficam os GIFs.
#define GIF_DIR          "/gifs"
// Prefixo para o driver de filesystem POSIX do LVGL (LV_FS_POSIX_LETTER = 'F').
#define GIF_FS_LETTER    "F:"
// Ponto de montagem do SD_MMC (VFS do ESP-IDF), definido por installSD().
#define GIF_MOUNT        "/sdcard"
// Limite de GIFs indexados e intervalo de troca automatica.
#define MAX_GIFS         64
#define GIF_INTERVAL_MS  8000

static lv_obj_t   *gif_widget = NULL;   // objeto lv_gif que exibe a animacao
static lv_timer_t *gif_timer  = NULL;   // troca automatica entre GIFs
static String      gif_paths[MAX_GIFS]; // caminhos no formato "F:/sdcard/gifs/arq.gif"
static int         gif_count  = 0;
static int         gif_index  = 0;

// Extrai apenas o nome do arquivo de um caminho (compat. com variacoes de name()).
static String gif_base_name(const String &path)
{
    int slash = path.lastIndexOf('/');
    return (slash >= 0) ? path.substring(slash + 1) : path;
}

static bool gif_is_gif(const String &name)
{
    String n = name;
    n.toLowerCase();
    return n.endsWith(".gif");
}

// Varre a pasta /gifs do SD e monta a lista de caminhos para o LVGL.
static void gif_scan()
{
    gif_count = 0;
    File dir = SD_MMC.open(GIF_DIR);
    if (!dir || !dir.isDirectory()) {
        LOGW("GIF", "pasta %s nao encontrada no SD", GIF_DIR);
        return;
    }
    for (File f = dir.openNextFile(); f && gif_count < MAX_GIFS; f = dir.openNextFile()) {
        if (!f.isDirectory()) {
            String base = gif_base_name(String(f.name()));
            if (gif_is_gif(base)) {
                gif_paths[gif_count++] = String(GIF_FS_LETTER) + GIF_MOUNT + GIF_DIR + "/" + base;
            }
        }
        f.close();
    }
    dir.close();
    LOGI("GIF", "%d arquivo(s) encontrado(s)", gif_count);
}

// Exibe o GIF de indice informado (com wrap-around). A centralizacao e feita
// pelo layout flex do container (ui_GIFPlayLoadedBox).
static void gif_show(int idx)
{
    if (gif_count == 0 || gif_widget == NULL) {
        return;
    }
    gif_index = ((idx % gif_count) + gif_count) % gif_count;
    lv_gif_set_src(gif_widget, gif_paths[gif_index].c_str());
}

// Troca automatica de GIF no intervalo definido.
static void gif_timer_cb(lv_timer_t *t)
{
    if (gif_count > 1) {
        gif_show(gif_index + 1);
    }
}

// Popula a tela GIFLoadedScreen (gerada no SquareLine) com o player de GIFs.
// Chamar depois de ui_init() (quando ui_GIFPlayLoadedBox ja existe).
static void gif_player_init()
{
    gif_scan();

    if (gif_count == 0) {
        lv_obj_t *label = lv_label_create(ui_GIFPlayLoadedBox);
        lv_label_set_text(label, "Nenhum GIF em " GIF_DIR);
        lv_obj_center(label);
        return;
    }

    // Centraliza o GIF dentro do container flex da tela gerada
    lv_obj_set_flex_align(ui_GIFPlayLoadedBox, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    gif_widget = lv_gif_create(ui_GIFPlayLoadedBox);
    gif_show(0);

    gif_timer = lv_timer_create(gif_timer_cb, GIF_INTERVAL_MS, NULL);
}

// ---- Logica customizada da UI (mantida fora da pasta lib/ui gerada) ----
// Fluxo: LogoScreen -> GIFScreen ("Buscando...") -> GIFLoadedScreen (player).

// Apos exibir a tela de "Buscando..." por um instante, vai para a GIFLoadedScreen.
static void go_to_gifloaded_cb(lv_timer_t *t)
{
    lv_screen_load_anim(ui_GIFLoadedScreen, LV_SCR_LOAD_ANIM_FADE_ON, 500, 0, false);
}

// Ao carregar a LogoScreen, apos um pequeno delay, vai para a tela de busca.
static void on_logo_loaded(lv_event_t *e)
{
    lv_screen_load_anim(ui_GIFScreen, LV_SCR_LOAD_ANIM_FADE_ON, 500, 1500, false);
}

// Ao carregar a GIFScreen (loading), agenda a troca para a GIFLoadedScreen.
static void on_gifscreen_loaded(lv_event_t *e)
{
    lv_timer_t *t = lv_timer_create(go_to_gifloaded_cb, 1500, NULL);
    lv_timer_set_repeat_count(t, 1);   // dispara uma vez e se auto-remove
}

// Ao abrir a tela de busca de WiFi, inicia a varredura de redes.
static void on_wifi_listener_loaded(lv_event_t *e)
{
    wifi_start_scan();
}

// Registra os callbacks de eventos das telas. Chamar depois de ui_init().
static void app_ui_hooks()
{
    lv_obj_add_event_cb(ui_LogoScreen, on_logo_loaded, LV_EVENT_SCREEN_LOADED, NULL);
    lv_obj_add_event_cb(ui_GIFScreen, on_gifscreen_loaded, LV_EVENT_SCREEN_LOADED, NULL);
    lv_obj_add_event_cb(ui_WIFIListenerScreen, on_wifi_listener_loaded, LV_EVENT_SCREEN_LOADED, NULL);
}

void setup()
{
    // Inicializa o painel (display + touch). Detecta o modelo automaticamente.
    if (!panel.begin()) {
        while (1) {
            printf("Erro: falha ao inicializar o painel T-RGB\n");
            delay(1000);
        }
    }

    // Monta o cartao SD (necessario para ler os GIFs em /gifs)
    bool sd_ok = panel.installSD();

    // Inicializa o sistema de log no SD (depende do SD montado). Mesmo sem SD,
    // os logs seguem saindo pelo Serial.
    log_begin();
    if (sd_ok) {
        LOGI("SD", "cartao montado com sucesso");
    } else {
        LOGW("SD", "cartao nao encontrado/nao montado");
    }

    // Inicializa o LVGL
    lv_init();

    // Fonte de tick do LVGL (em milissegundos)
    lv_tick_set_cb((lv_tick_get_cb_t)millis);

    // Cria o display e registra os buffers na PSRAM (renderizacao parcial)
    const uint32_t hor_res = panel.width();
    const uint32_t ver_res = panel.height();
    const uint32_t buf_pixels = hor_res * ver_res / 4;
    const size_t buf_bytes = buf_pixels * sizeof(lv_color_t);

    lv_buf1 = (lv_color_t *)ps_malloc(buf_bytes);
    lv_buf2 = (lv_color_t *)ps_malloc(buf_bytes);
    assert(lv_buf1 && lv_buf2);

    lv_display_t *disp = lv_display_create(hor_res, ver_res);
    lv_display_set_flush_cb(disp, disp_flush_cb);
    lv_display_set_buffers(disp, lv_buf1, lv_buf2, buf_bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);

    // Registra o dispositivo de entrada (touch)
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, touch_read_cb);

    // Inicializa a interface criada no SquareLine
    ui_init();

    // Cria o player de GIFs (varre o SD e monta a tela dedicada)
    gif_player_init();

    // Registra a logica customizada da UI (transicoes, eventos, etc.)
    app_ui_hooks();

    // Inicializa o WiFi (carrega credenciais salvas e tenta reconectar)
    wifi_begin();

    // Liga o backlight
    panel.setBrightness(16);
}

void loop()
{
    wifi_loop();
    lv_timer_handler();
    delay(2);
}
