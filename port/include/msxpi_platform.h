/*
 * MSXPi - interface entre o nucleo do openMSX (core 1) e a camada de
 * plataforma Circle (core 0). Implementada em src/platform/.
 */
#ifndef MSXPI_PLATFORM_H
#define MSXPI_PLATFORM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Quadro do MSX ja normalizado pelo openMSX para 320x240 (pixels ABGR8888,
 * R no byte baixo). A plataforma escala para a tela HDMI (480x320). */
void msxpi_video_present(const uint32_t* const* lines, int numLines);
/* Tela de alta resolucao (480 linhas): o quadro vem em linhas de 640 pixels
 * (240 linhas, dobradas na tela, ou 480 no modo entrelacado), sem reducao,
 * para os modos de 512 colunas (WIDTH 80, SCREEN 6/7) ficarem nitidos. */
int msxpi_video_hires(void);
void msxpi_video_present_hi(const uint32_t* const* lines, int numLines);
/* Fim de quadro (troca de buffer / sincronismo). */
void msxpi_video_flush(void);

/* Tempo monotono em nanossegundos e espera ativa. */
uint64_t msxpi_time_ns(void);
void msxpi_delay_us(uint32_t us);
void msxpi_yield(void);

/* Mensagens do emulador para o log/console da plataforma. */
void msxpi_log(const char* text);

/* Servicos periodicos da plataforma (USB plug-and-play etc.), chamado pelo
 * shim SDL a cada SDL_PollEvent. */
void msxpi_platform_poll(void);

/* ---- entrada: eventos brutos produzidos pela plataforma (IRQ) ---- */
enum { MSXPI_IN_KEY = 1, MSXPI_IN_MOUSE = 2 };
typedef struct msxpi_input_event {
	int type;
	/* teclado: scancode HID USB + estado */
	int scancode;
	int down;
	/* mouse: deslocamento relativo, botoes (bit0=esq, bit1=dir, bit2=meio), roda */
	int dx, dy, buttons, wheel;
} msxpi_input_event;
/* Retorna 1 e preenche 'ev' se houver evento pendente. */
int msxpi_input_next(msxpi_input_event* ev);

/* Tecla que abre o menu do MSXPi (scancode HID; padrao F12). */
int msxpi_menu_scancode(void);
/* Chamado pelo shim quando a tecla de menu e pressionada. */
void msxpi_request_menu(void);
/* Tecla do console Tcl (F10) e conversao tecla -> caractere ASCII. */
void msxpi_request_console(void);
int msxpi_key_char(int scancode, int shift, int caps);
/* Layout do teclado: 0 = US, 1 = ABNT2. */
int msxpi_keyboard_layout(void);

/* ---- audio: fila do dispositivo de som (PWM/HDMI), estereo float32 ---- */
int  msxpi_audio_open(int freq, int frames);    /* devolve a frequencia real ou 0 */
void msxpi_audio_close(void);
int  msxpi_audio_write(const float* frames, int numFrames); /* devolve frames aceitos */
int  msxpi_audio_queued(void);                  /* frames ainda na fila */
void msxpi_audio_clear(void);
void msxpi_audio_pause(int pause);

/* Acesso ao HD emulado (IDE/Nextor): acende o LED "HD" do painel. */
void msxpi_hd_activity(void);

#ifdef __cplusplus
}
#endif

#endif
