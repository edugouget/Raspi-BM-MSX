// MSXPi - imagens de disquete/HD do MSX (.dsk) montadas como unidades do FatFs
// ("DSK1:" e "DSK2:"), para o gerenciador de arquivos e o editor trabalharem
// dentro delas como numa pasta comum.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct DskPart { uint32_t start, count; };   // em setores de 512 bytes

constexpr int DSK_SLOTS = 2;

// Volumes FAT12/16 da imagem: um so (disquete) ou as particoes de um HD.
// Vazio se a imagem nao puder ser aberta; 'err' diz o motivo.
std::vector<DskPart> dsk_partitions(const std::string& file, std::string& err);
// Monta um volume; devolve o numero da unidade (0 = "DSK1:", 1 = "DSK2:") ou -1.
int dsk_mount(const std::string& file, const DskPart& part, bool readOnly, std::string& err);
void dsk_unmount(int slot);

// Unidade a que o caminho pertence ("DSK1:/X" -> 0) ou -1
int dsk_index(const std::string& path);
std::string dsk_root(int slot);               // "DSK1:/"
const std::string& dsk_file(int slot);        // arquivo da imagem ("" = livre)
bool dsk_readonly(int slot);
// A imagem montada em algum slot e 'path' ou esta dentro da pasta 'path'?
bool dsk_in_use(const std::string& path);

// O MSX-DOS so conhece nomes 8.3 em maiusculas. Para um caminho dentro de uma
// imagem, devolve o mesmo caminho com o ultimo nome convertido (sem acentos;
// nomes longos viram NOME~1.EXT). Fora das imagens devolve o proprio caminho.
std::string dsk_fix_name(const std::string& path);
