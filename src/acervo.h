// MSXPi - navegador de acervos na internet (File-Hunter ou outro servidor com
// listagem de pastas). Baixa para /msxpi/download.
#pragma once

#include <string>

class MenuHost;
namespace txt { class Screen; struct KeyIn; }

void RunDownloadBrowser(MenuHost& host);

// Pergunta como usar um .zip/.gz no MSX (ROM, disquete ou fita) e coloca. Sem
// host (ou MSX parado) so oferece as opcoes 'extra' (letras em extraKeys); a
// escolhida vai para *chosen. Devolve a mensagem de resultado ("" = cancelado);
// *ok = false se deu erro.
std::string InsertZipAsk(txt::Screen& scr, txt::KeyIn& keys, MenuHost* host, const std::string& path,
                         const std::string& extra, const char* extraKeys, char* chosen, bool* ok);
