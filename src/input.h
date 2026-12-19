// MSXPi - fila de entrada (produtor: IRQ USB; consumidor: laco principal)
#pragma once
#include "msxpi_platform.h"

void msxpi_input_push(const msxpi_input_event& ev);
void msxpi_input_flush();
// Estado do menu (pedido pela tecla de menu, atendido no laco principal)
bool msxpi_menu_requested();
void msxpi_menu_clear_request();
bool msxpi_console_requested();
void msxpi_console_clear_request();
// Configura layout/tecla de menu a partir da configuracao
void msxpi_input_configure(int layout, int menuScancode);
// Converte nome de tecla ("F12", "F11", "PAUSE", "SCROLLLOCK") em scancode HID
int msxpi_scancode_from_name(const char* name);
