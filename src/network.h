// MSXPi - rede (Ethernet do Pi 3B+ ou Wi-Fi) com servidor web de arquivos.
// Abra http://<ip-do-pi>/ (ou http://msxpi.local/) no navegador do PC ou celular
// para listar, baixar, enviar, apagar e editar arquivos do cartao SD.
#pragma once

#include <string>
#include <vector>

struct MSXPiConfig;

// Liga a rede conforme cfg.network ("ethernet" ou "wifi"). Pode ser chamada uma
// unica vez por boot (trocar o tipo exige reiniciar). false + *err se falhar.
bool net_start(const MSXPiConfig& cfg, std::string* err);
bool net_started();
// Da tempo as tarefas de rede (chamada nos lacos principais; barato se desligada)
void net_service();
// Espera ociosa que deixa a rede trabalhar (usada por msxpi_delay_us)
bool net_sleep_us(unsigned us);
// Estado legivel: tipo, enlace, IP, endereco da pagina
std::string net_status();
std::string net_url();           // "http://192.168.0.10/" ou "" se ainda sem IP
const char* net_kind();          // "Ethernet", "Wi-Fi" ou ""

// ---- Wi-Fi (o chip liga uma vez; a rede pode ser trocada sem reiniciar)
struct WifiAp { std::string ssid; int rssi; int channel; std::string sec; bool known; };
std::vector<WifiAp> net_wifi_scan();     // alguns segundos; nao desconecta
bool net_wifi_connect(const MSXPiConfig& cfg, const std::string& ssid, const std::string& pass, std::string* err);
bool net_wifi_known(const std::string& ssid, std::string* pass); // rede ja salva?
bool net_wifi_forget(const std::string& ssid);
std::vector<std::string> net_wifi_known_list();
int  net_wifi_wrong_key();               // >0: o roteador recusou a senha
bool net_wifi_connected();
bool net_wifi_chip_up();
std::string net_wifi_ssid();
std::string net_mac(); // "B8:27:EB:..." da placa em uso
void net_wifi_off();                     // desconecta e desliga o radio (W liga de novo)
bool net_wifi_is_off();

// Tela de rede do menu (liga a rede, mostra IP e transferencias)
void RunNetworkScreen(MSXPiConfig& cfg);
