// MSXPi - arquivos .zip no gerenciador de arquivos.
//
// Um .zip aberto e extraido para uma pasta de trabalho (/msxpi/user/zipN) e
// todas as operacoes do gerenciador valem dentro dela. Ao fechar, se algo
// mudou, o .zip e regravado: o que nao mudou e copiado como estava.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

constexpr int ZIP_SLOTS = 4;   // pode haver .zip dentro de .zip

// andamento: bytes feitos, total e nome atual (OEM); false = cancelar
using ZipPoll = std::function<bool(uint64_t, uint64_t, const std::string&)>;

// Extrai para a pasta de trabalho; devolve o numero ou -1 (err)
int zip_mount(const std::string& file, std::string& err, const ZipPoll& poll);
bool zip_changed(int slot);
// Regrava o .zip com o conteudo da pasta (o original so e trocado no fim)
bool zip_save(int slot, std::string& err, const ZipPoll& poll);
// Apaga a pasta de trabalho. keep = a guarda como /msxpi/user/zip-recuperado-N
// (devolve o caminho), para nao perder edicoes que nao puderam ser gravadas.
std::string zip_unmount(int slot, bool keep = false);

int zip_index(const std::string& path);       // zip a que o caminho pertence ou -1
std::string zip_root(int slot);
const std::string& zip_file(int slot);        // "" = livre
// o .zip (ou a pasta de trabalho dele) e 'path' ou esta dentro de 'path'?
bool zip_in_use(const std::string& path);

// Extrai tudo para 'dest' (criada se preciso), substituindo os de mesmo nome
bool zip_extract(const std::string& file, const std::string& dest, unsigned& count, std::string& err, const ZipPoll& poll);
// Cria 'file' com os itens (nomes) da pasta 'dir'
bool zip_create(const std::string& file, const std::string& dir, const std::vector<std::string>& names,
                unsigned& count, std::string& err, const ZipPoll& poll);
