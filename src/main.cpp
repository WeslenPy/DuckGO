#include <Arduino.h>
#include <LilyGo_RGBPanel.h>
#include "lvgl.h"
#include "ui.h"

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

// ---- Logica customizada da UI (mantida fora da pasta lib/ui gerada) ----
// Ao carregar a LogoScreen, apos um pequeno delay, transiciona para a
// HomeScreen com animacao de fade. Delay e animacao sao nao-bloqueantes.
static void on_logo_loaded(lv_event_t *e)
{
    lv_screen_load_anim(ui_HomeScreen, LV_SCR_LOAD_ANIM_FADE_ON, 500, 1500, false);
}

// Registra os callbacks de eventos das telas. Chamar depois de ui_init().
static void app_ui_hooks()
{
    lv_obj_add_event_cb(ui_LogoScreen, on_logo_loaded, LV_EVENT_SCREEN_LOADED, NULL);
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

    // Registra a logica customizada da UI (transicoes, eventos, etc.)
    app_ui_hooks();

    // Liga o backlight
    panel.setBrightness(16);
}

void loop()
{
    lv_timer_handler();
    delay(2);
}
