// MSXPi - configuracao lida de USB:/msxpi/msxpi.ini
#pragma once

#include <string>
#include <utility>
#include <vector>

// acervo padrao do navegador de downloads (troca com F2 ou download_url= no msxpi.ini)
#define MSXPI_DOWNLOAD_URL "https://download.file-hunter.com/"

struct MSXPiConfig {
	std::string machine = "Panasonic_FS-A1WSX"; // maquina padrao (MSX2+) se o msxpi.ini nao disser outra
	std::vector<std::string> extensions; // ex.: ide, SunriseIDE_Nextor, gfx9000, fmpac
	std::string carta, cartb;            // ROMs de cartucho
	std::string diska, diskb;            // imagens .dsk (ou diretorio)
	std::string hda;                     // imagem de HD para IDE Sunrise / Nextor
	std::string cassette;                // .cas / .wav
	std::string audio = "both";          // both (HDMI e P2 juntos), pwm (P2 3,5mm), hdmi ou none (sem som)
	std::string keyboard = "abnt2";      // us ou abnt2
	std::string emulator = "menu";      // ao ligar: menu (escolher), openmsx ou tic80
	std::string menuKey = "F12";         // tecla que abre o menu
	std::string videoSource = "auto";    // imagem com GFX9000/V9990: auto, msx ou gfx9000
	std::string overlay = "right";       // painel de LEDs/FPS: right, left ou off
	std::string sdcache = "on";          // cache de setores do cartao: on ou off
	// rede (transferencia de arquivos pelo navegador): off, ethernet ou wifi
	std::string network = "off";
	std::string wifiSSID, wifiPassword;  // rede Wi-Fi (WPA/WPA2; senha vazia = rede aberta)
	std::string wifiCountry = "BR";      // pais (canais permitidos)
	std::string ip, netmask, gateway, dns; // vazio = DHCP
	std::string webPassword;             // senha da pagina web (usuario "msxpi"); vazio = sem senha
	std::string downloadURL = MSXPI_DOWNLOAD_URL; // servidor do navegador de downloads
	std::vector<std::string> extraArgs;  // argumentos extras de linha de comando do openMSX
	std::vector<std::string> commands;   // comandos openMSX executados apos ligar

	// Le o arquivo; devolve false se nao existir (mantem os padroes).
	bool Load(const char* path);
	// Grava (usado pelo menu ao "salvar como padrao").
	bool Save(const char* path) const;
};

// Altera (ou acrescenta) chaves no msxpi.ini mantendo o resto do arquivo e os
// comentarios. Uma linha "#chave=..." de exemplo e substituida se a chave nao existir.
bool IniSet(const char* path, const std::vector<std::pair<std::string, std::string>>& kv);

// raiz dos arquivos no pendrive
#define MSXPI_ROOT       "/msxpi"
#define MSXPI_INI        MSXPI_ROOT "/msxpi.ini"
#define MSXPI_DOWNLOAD   MSXPI_ROOT "/download"
#define MSXPI_SHARE      MSXPI_ROOT "/share"
#define MSXPI_SAVESTATES MSXPI_ROOT "/user/savestates"
#define MSXPI_USER       MSXPI_ROOT "/user"
