// MSXPi - painel lateral sobre a imagem do MSX (LEDs, FPS e mensagens).
// Fica na sobra lateral da tela (quando o modo HDMI e mais largo que 3:2) ou,
// sem sobra, sobre a borda lateral do MSX; mensagens na borda de cima.
#pragma once
#include <cstdint>

enum OverlayLed { OVL_POWER, OVL_CAPS, OVL_KANA, OVL_PAUSE, OVL_TURBO, OVL_FDD, OVL_HD, OVL_NUM };
enum OverlaySide { OVL_OFF = 0, OVL_RIGHT = 1, OVL_LEFT = 2 };

void overlay_set_side(int side);         // OVL_OFF / OVL_RIGHT / OVL_LEFT
int  overlay_side();
int  overlay_side_from_name(const char* name); // "right"/"left"/"off" (e portugues)
const char* overlay_side_name(int side);  // nome para o msxpi.ini
void overlay_set_led(int led, bool on);
void overlay_message(const char* text);   // aparece ~3 s na borda de cima
// Topo do painel: nome da maquina (name; shortName para o painel estreito).
// Base: RAM do MSX (KB) e os processadores de video; vdp2 vazio sem GFX9000.
void overlay_set_machine(const char* name, const char* shortName, unsigned ramKB,
                         const char* vdp, const char* vdp2);
void overlay_set_video_source(int which); // 0 = VDP do MSX, 1 = V9990 (GFX9000)

// Usados pelo video: a imagem do MSX (480 colunas) comeca na coluna *imgX da tela
// e deve preencher so as colunas [x0, x1) dela; overlay_row pinta o resto de cada
// linha (painel, faixas, mensagem) logo depois, sem cintilar.
void overlay_frame_begin(unsigned width, unsigned height, unsigned* imgX, unsigned* x0, unsigned* x1);
void overlay_row(unsigned y, uint16_t* row);
// Chamado no laco principal: redesenha o painel se a imagem estiver parada (pausa).
void overlay_service();
