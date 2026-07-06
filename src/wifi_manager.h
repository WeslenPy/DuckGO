#pragma once

// Gerenciador de WiFi: busca de redes, conexao com dialogo de senha,
// persistencia de credenciais (NVS) e reconexao automatica.
//
// Obs.: o nome do arquivo evita "wifi.h" de proposito, pois no Windows
// (sistema de arquivos case-insensitive) ele colidiria com o <WiFi.h> do ESP32.
//
// Uso:
//   - wifi_begin()      no setup(), depois de ui_init()
//   - wifi_loop()       a cada iteracao do loop()
//   - wifi_start_scan() para iniciar uma varredura (ex.: ao abrir a
//                       WIFIListenerScreen). Ao terminar, popula a lista na
//                       WIFILoadedScreen e navega para ela.

#ifdef __cplusplus
extern "C" {
#endif

void wifi_begin(void);
void wifi_loop(void);
void wifi_start_scan(void);
bool wifi_is_connected(void);

// Apaga as credenciais salvas (NVS) e desconecta. Util quando uma senha
// errada ficou presa e o dispositivo entra em loop de AUTH_EXPIRE.
void wifi_forget(void);

#ifdef __cplusplus
}
#endif
