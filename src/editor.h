// MSXPi - editor de texto local (fora do MSX) para arquivos de configuracao
// (xml, ini, txt, md, tcl...). Usa a tela inteira e o teclado USB.
#pragma once

#include <string>

class MenuHost;
// Gerenciador de arquivos (dois paineis). Com host, Enter numa ROM, disquete ou
// fita coloca no MSX. Volta quando o usuario sai (Esc/F10).
void RunFileManager(const std::string& startDir, MenuHost* host = nullptr);
inline void RunFileEditor(const std::string& startDir) { RunFileManager(startDir); }
// Edita um arquivo (cria se nao existir). Devolve true se algo foi salvo.
bool RunTextEditor(const std::string& path);
