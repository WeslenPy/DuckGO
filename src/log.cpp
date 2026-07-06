#include <Arduino.h>
#include <FS.h>
#include <SD_MMC.h>
#include <stdarg.h>
#include "log.h"

// Arquivo de log no cartao SD. Quando passa de LOG_MAX_SIZE, o arquivo atual
// vira ".1" (mantemos apenas uma geracao antiga) e um novo e iniciado.
#define LOG_DIR       "/logs"
#define LOG_FILE      "/logs/duckgo.log"
#define LOG_FILE_OLD  "/logs/duckgo.log.1"
#define LOG_MAX_SIZE  (256 * 1024)   // ~256 KB

static File log_file;
static bool log_ready = false;

static const char *level_str(log_level_t level)
{
    switch (level) {
        case LOG_WARN:  return "WARN";
        case LOG_ERROR: return "ERRO";
        default:        return "INFO";
    }
}

// Rotaciona o log se o arquivo atual estiver grande demais.
static void log_rotate_if_needed()
{
    File f = SD_MMC.open(LOG_FILE, FILE_READ);
    if (!f) {
        return;
    }
    size_t sz = f.size();
    f.close();
    if (sz > LOG_MAX_SIZE) {
        SD_MMC.remove(LOG_FILE_OLD);
        SD_MMC.rename(LOG_FILE, LOG_FILE_OLD);
    }
}

bool log_begin(void)
{
    if (log_ready) {
        return true;
    }

    if (!SD_MMC.exists(LOG_DIR)) {
        SD_MMC.mkdir(LOG_DIR);
    }

    log_rotate_if_needed();

    log_file = SD_MMC.open(LOG_FILE, FILE_APPEND);
    log_ready = (bool)log_file;

    if (log_ready) {
        log_file.printf("\n==== BOOT (t=%lu ms) ====\n", (unsigned long)millis());
        log_file.flush();
    } else {
        Serial.println("[log] AVISO: nao foi possivel abrir o log no SD");
    }
    return log_ready;
}

void log_write(log_level_t level, const char *tag, const char *fmt, ...)
{
    char msg[224];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    char line[288];
    snprintf(line, sizeof(line), "[%8lu][%s][%s] %s",
             (unsigned long)millis(), level_str(level), tag ? tag : "-", msg);

    Serial.println(line);

    if (log_ready) {
        log_file.println(line);
        log_file.flush();   // grava a cada linha p/ sobreviver a brownout/crash
    }
}

void log_flush(void)
{
    if (log_ready) {
        log_file.flush();
    }
}
