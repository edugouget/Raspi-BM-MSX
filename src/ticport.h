// MSXPi - TIC-80 (computador de fantasia, https://github.com/nesbox/TIC-80) sobre
// a mesma plataforma do emulador de MSX. Os arquivos ficam em /tic80.
#pragma once

#define MSXPI_TIC80     "/tic80"
#define MSXPI_TIC80_OLD "/msxpi/tic80" // ate a v0.2.0

// Abre o estudio do TIC-80 e volta quando o usuario sai (comando "exit" ou Ctrl+Q)
void RunTic80();
