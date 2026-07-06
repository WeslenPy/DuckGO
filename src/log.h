#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LOG_INFO,
    LOG_WARN,
    LOG_ERROR,
} log_level_t;

// Inicializa o sistema de log. Deve ser chamado DEPOIS de o SD estar montado
// (panel.installSD()). Retorna true se o arquivo no SD foi aberto com sucesso.
// Mesmo que retorne false, os logs continuam saindo pelo Serial.
bool log_begin(void);

// Escreve uma linha formatada de log (Serial + arquivo no SD).
void log_write(log_level_t level, const char *tag, const char *fmt, ...);

// Forca a gravacao do buffer no cartao SD.
void log_flush(void);

#ifdef __cplusplus
}
#endif

// Atalhos de uso: LOGI("WIFI", "conectando a %s", ssid);
#define LOGI(tag, ...) log_write(LOG_INFO,  (tag), __VA_ARGS__)
#define LOGW(tag, ...) log_write(LOG_WARN,  (tag), __VA_ARGS__)
#define LOGE(tag, ...) log_write(LOG_ERROR, (tag), __VA_ARGS__)
