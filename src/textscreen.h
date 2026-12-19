// MSXPi - tela de texto em tela cheia (fonte 8x16 Latin-1 da Circle), usada pelo
// editor de arquivos e pela tela de rede. Desenha direto no framebuffer (RGB565).
#pragma once

#include <circle/chargenerator.h>
#include <cstdint>
#include <string>

namespace txt {

constexpr uint16_t BLACK = 0x0000, GRAY = 0xC618, DGRAY = 0x4208, WHITE = 0xFFFF,
                   YELLOW = 0xFFE0, RED = 0xF9E7, GREEN = 0x07E0, CYAN = 0x07FF,
                   BLUE = 0x18E3, SEL = 0x2A69, BAR = 0x31A6;

// decodifica UTF-8 (bytes invalidos viram o proprio byte, como Latin-1)
std::u32string fromUtf8(const std::string& s, bool* valid = nullptr);
std::string toUtf8(const std::u32string& s);
// nomes de arquivo do FatFs estao na pagina de codigo OEM (850)
std::u32string fromOem(const std::string& s);
std::string toOem(const std::u32string& s);

class Screen
{
public:
	bool Begin();                 // le o tamanho do framebuffer; false se nao houver
	unsigned Cols() const { return cols; }
	unsigned Rows() const { return rows; }
	void Clear(uint16_t bg);
	void FillRow(unsigned row, uint16_t bg);
	// escreve a partir de (col,row), cortando na largura; devolve colunas usadas
	unsigned Text(unsigned col, unsigned row, const std::u32string& s, uint16_t fg, uint16_t bg);
	unsigned Text(unsigned col, unsigned row, const std::string& utf8, uint16_t fg, uint16_t bg)
	{ return Text(col, row, fromUtf8(utf8), fg, bg); }
	void Char(unsigned col, unsigned row, char32_t c, uint16_t fg, uint16_t bg);

private:
	CCharGenerator font{Font8x16};
	uint8_t* base = nullptr;
	unsigned pitch = 0, cols = 0, rows = 0;
};

// ---- teclado (scancodes HID) e entrada de texto em tela cheia
enum : int {
	K_ENTER = 0x28, K_ESC = 0x29, K_BS = 0x2A, K_TAB = 0x2B, K_F1 = 0x3A, K_F2 = 0x3B,
	K_F3 = 0x3C, K_F10 = 0x43, K_INS = 0x49, K_HOME = 0x4A, K_PGUP = 0x4B, K_DEL = 0x4C,
	K_END = 0x4D, K_PGDN = 0x4E, K_RIGHT = 0x4F, K_LEFT = 0x50, K_DOWN = 0x51, K_UP = 0x52,
	K_KPENTER = 0x58,
};
constexpr int letter(char c) { return 0x04 + (c - 'a'); }
uint64_t nowMs();

struct KeyIn
{
	bool shift = false, ctrl = false, alt = false, caps = false;
	int held = -1;
	uint64_t next = 0;

	char32_t dead = 0;          // acento pendente (tecla morta do ABNT2)

	void Reset();
	int Next();                 // proxima tecla (repete as seguradas) ou -1
	char32_t Char(int sc) const; // caractere da tecla, sem acentos (0 se nao for texto)
	// Texto digitado pela tecla, compondo acentos do ABNT2 (´ ` ~ ^ ¨ + letra).
	// Vazio para tecla morta (fica pendente) ou tecla que nao e texto.
	std::u32string Text(int sc);
};

// espera curta que atende USB, cache do cartao e rede
void idle();
// Linha de entrada na ultima linha da tela. Enter = true, Esc = false.
bool PromptLine(Screen& scr, KeyIn& keys, const std::string& label, std::u32string& val, bool hidden = false);
// Pergunta de uma tecla na ultima linha; devolve a letra (minuscula) ou 0 (Esc)
char Ask(Screen& scr, KeyIn& keys, const std::string& msg, const char* accepted);

} // namespace txt
