// MSXPi - login em redes com portal de acesso (captive portal)
#pragma once
#include "textscreen.h"

enum class Portal {
	Online,     // a internet ja responde (ou nao da para saber)
	LoggedIn,   // havia portal e o login foi aceito
	Refused,    // cancelado, recusado ou pagina que nao sabemos usar (ver 'why')
};
// Testa a rede e, se houver portal, faz o login: com os dados salvos para esta
// rede ou perguntando na tela.
Portal PortalCheck(txt::Screen& scr, txt::KeyIn& keys, std::string* why);
