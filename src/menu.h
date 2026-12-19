// MSXPi - menu de configuracao (LVGL), aberto com a tecla de menu (F12)
#pragma once

#include <string>
#include <vector>

struct MSXPiConfig;

class MenuHost
{
public:
	virtual ~MenuHost() = default;
	// Emulador em execucao? (false = falhou ao iniciar; menu so edita a configuracao)
	virtual bool Running() const = 0;
	// Executa um comando openMSX; devolve "" em caso de sucesso ou a mensagem de erro.
	virtual std::string Execute(const std::string& cmd, std::string* result = nullptr) = 0;
	virtual MSXPiConfig& Config() = 0;
	virtual std::vector<std::string> Machines() = 0;
	virtual std::vector<std::string> Extensions() = 0;
	virtual std::vector<std::string> ActiveExtensions() = 0;
	virtual std::string CurrentMachine() = 0;
	// Completa a linha (Tab do console): devolve a linha completada e, quando
	// nada mais pode ser completado, as opcoes em *candidates.
	virtual std::string Complete(const std::string& line, std::vector<std::string>* candidates)
	{ (void)candidates; return line; }
};

enum class MenuResult { Continue, Reboot, Halt };

// Mostra o menu ate o usuario voltar ao emulador. 'message' aparece no topo
// (ex.: erro de inicializacao).
MenuResult RunMenu(MenuHost& host, const std::string& message);

// Quotes a string as a Tcl word.
std::string TclQuote(const std::string& s);
