// MSXPi - escolha do emulador, logo depois da tela inicial
#pragma once

struct MSXPiConfig;

enum class Launch { OpenMSX, Tic80, PowerOff };

// Mostra o menu e espera a escolha. 'sel' = linha marcada ao abrir (0 openMSX, 1 TIC-80)
Launch RunLauncher(int sel);
