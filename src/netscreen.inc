// MSXPi - tela de rede (incluida no fim de network.cpp)
namespace {

std::string fmtBytes(uint64_t n)
{
	char b[32];
	if (n < 10240) snprintf(b, sizeof b, "%u B", unsigned(n));
	else if (n < 10ull << 20) snprintf(b, sizeof b, "%.1f KB", double(n) / 1024);
	else snprintf(b, sizeof b, "%.1f MB", double(n) / 1048576);
	return b;
}

void statusLine(Screen& scr, const std::string& msg, uint16_t color)
{
	unsigned sr = scr.Rows() - 2;
	scr.FillRow(sr, BAR);
	scr.Text(1, sr, msg, color, BAR);
}

// Pede a senha (F2 mostra/esconde) e confere o formato antes de tentar.
bool askPassword(Screen& scr, KeyIn& keys, const std::string& ssid, std::string& pass)
{
	std::u32string v = fromUtf8(pass);
	for (;;) {
		if (!PromptLine(scr, keys, "Senha de \"" + ssid + "\" (F2 mostra/esconde, Esc cancela): ", v, true)) return false;
		std::string p = toUtf8(v);
		if (validPass(p) && !p.empty()) { pass = p; return true; }
		statusLine(scr, p.empty() ? "Esta rede pede senha." : "Senha WPA tem de 8 a 63 caracteres (tem " + std::to_string(p.size()) + "). Confira e digite de novo.", RED);
	}
}

// Lista de redes: devolve true se comecou a conectar em alguma
bool wifiList(Screen& scr, KeyIn& keys, MSXPiConfig& cfg, std::string& msg, uint16_t& msgColor)
{
	std::vector<WifiAp> aps;
	size_t cur = 0, top = 0;
	bool rescan = true;
	std::string note;
	uint16_t noteColor = GREEN;
	for (;;) {
		unsigned rows = scr.Rows(), cols = scr.Cols();
		if (rescan) {
			rescan = false;
			scr.Clear(BLACK);
			scr.FillRow(0, BLUE);
			scr.Text(0, 0, " Redes Wi-Fi", WHITE, BLUE);
			scr.Text(2, 2, "Buscando redes Wi-Fi (alguns segundos)...", YELLOW, BLACK);
			aps = net_wifi_scan();
			cur = top = 0;
			note = aps.empty() ? "Nenhuma rede encontrada. A: buscar de novo   O: digitar o nome" : "";
			noteColor = YELLOW;
		}
		unsigned listRows = rows > 6 ? rows - 6 : 1;
		if (cur < top) top = cur;
		if (cur >= top + listRows) top = cur - listRows + 1;
		scr.Clear(BLACK);
		scr.FillRow(0, BLUE);
		scr.Text(0, 0, " Redes Wi-Fi encontradas (" + std::to_string(aps.size()) + ")", WHITE, BLUE);
		scr.Text(2, 2, "Rede", GRAY, BLACK);
		scr.Text(cols > 52 ? cols - 46 : 30, 2, "Sinal        Canal  Seguranca", GRAY, BLACK);
		for (unsigned r = 0; r < listRows && top + r < aps.size(); ++r) {
			const WifiAp& a = aps[top + r];
			unsigned row = 3 + r;
			bool s = top + r == cur;
			uint16_t bg = s ? SEL : BLACK;
			scr.FillRow(row, bg);
			if (s) scr.Char(0, row, U'>', YELLOW, bg);
			scr.Text(2, row, a.ssid + (a.known ? "  (conhecida)" : ""), a.known ? GREEN : WHITE, bg);
			int bars = a.rssi >= -55 ? 4 : a.rssi >= -67 ? 3 : a.rssi >= -75 ? 2 : 1;
			char b[64];
			snprintf(b, sizeof b, "%-4s %4d dBm  %3d    %s", std::string(size_t(bars), '#').c_str(), a.rssi, a.channel, a.sec.c_str());
			scr.Text(cols > 52 ? cols - 46 : 30, row, std::string(b), bars >= 3 ? GREEN : bars == 2 ? YELLOW : RED, bg);
		}
		statusLine(scr, note, noteColor);
		scr.FillRow(rows - 1, BLACK);
		scr.Text(0, rows - 1, "Enter Conectar  A Buscar de novo  O Outra rede (oculta)  D Esquecer senha salva  Esc Voltar", CYAN, BLACK);

		int sc = keys.Next();
		while (sc < 0) { idle(); sc = keys.Next(); }
		if (sc == K_ESC) return false;
		if (sc == K_UP) { if (cur) --cur; continue; }
		if (sc == K_DOWN) { if (cur + 1 < aps.size()) ++cur; continue; }
		if (sc == K_PGUP) { cur = cur > listRows ? cur - listRows : 0; continue; }
		if (sc == K_PGDN) { cur = std::min(aps.empty() ? 0 : aps.size() - 1, cur + listRows); continue; }
		if (sc == letter('a')) { rescan = true; continue; }
		std::string ssid, sec;
		if (sc == letter('d') && !aps.empty()) {
			WifiAp& a = aps[cur];
			if (a.known && net_wifi_forget(a.ssid)) { a.known = false; note = "Senha de \"" + a.ssid + "\" esquecida."; noteColor = GREEN; }
			else { note = "\"" + a.ssid + "\" nao esta salva (redes do msxpi.ini ficam la)."; noteColor = YELLOW; }
			continue;
		}
		if (sc == letter('o')) {
			std::u32string v;
			if (!PromptLine(scr, keys, "Nome da rede (SSID): ", v) || v.empty()) continue;
			ssid = toUtf8(v);
			sec = "WPA2";
		} else if ((sc == K_ENTER || sc == K_KPENTER) && !aps.empty()) {
			ssid = aps[cur].ssid;
			sec = aps[cur].sec;
		} else continue;
		if (sec == "WPA3 (nao suportado)") { note = "Esta rede so aceita WPA3, que o MSXPi ainda nao suporta."; noteColor = RED; continue; }
		if (sec == "WEP") { note = "Redes WEP nao sao suportadas."; noteColor = RED; continue; }
		std::string pass;
		bool known = net_wifi_known(ssid, &pass);
		if (!known && sec != "aberta" && !askPassword(scr, keys, ssid, pass)) continue;
		std::string err;
		statusLine(scr, "Conectando a \"" + ssid + "\"...", YELLOW);
		if (!net_wifi_connect(cfg, ssid, pass, &err)) { note = "Erro: " + err; noteColor = RED; continue; }
		msg = known ? "Conectando com a senha salva de \"" + ssid + "\"..." : "Conferindo a senha com o roteador...";
		msgColor = YELLOW;
		return true;
	}
}

} // namespace

void RunNetworkScreen(MSXPiConfig& cfg)
{
	Screen scr;
	if (!scr.Begin()) return;
	KeyIn keys;
	keys.Reset();
	std::string msg;
	uint16_t msgColor = GREEN;
	uint64_t lastDraw = 0;
	bool dirty = true;
	bool wasConnected = net_wifi_connected();
	for (;;) {
		wifiPoll();
		uint64_t now = nowMs();
		if (g_Wifi && !wasConnected && net_wifi_connected()) {
			wasConnected = true;
			msg = "Conectado! A senha foi salva: nos proximos boots conecta sozinho (com network=wifi).";
			msgColor = GREEN;
			dirty = true;
		}
		if (g_Wifi && !net_wifi_connected()) wasConnected = false;
		if (dirty || now - lastDraw > 500) {
			lastDraw = now;
			dirty = false;
			scr.Clear(BLACK);
			scr.FillRow(0, BLUE);
			scr.Text(0, 0, " Rede e transferencia de arquivos", WHITE, BLUE);
			unsigned r = 2;
			auto line = [&](const std::string& label, const std::string& val, uint16_t c = WHITE) {
				scr.Text(2, r, label, GRAY, BLACK);
				scr.Text(18, r, val, c, BLACK);
				++r;
			};
			bool wrong = net_wifi_wrong_key() > 0 && !net_wifi_connected();
			if (!net_started()) {
				line("Rede:", "desligada", YELLOW);
				auto known = net_wifi_known_list();
				line("Redes salvas:", known.empty() ? "(nenhuma)" : std::to_string(known.size()) + ": " + known[0] + (known.size() > 1 ? ", ..." : ""));
				r++;
				scr.Text(2, r++, "Escolha como ligar:", WHITE, BLACK);
				scr.Text(4, r++, "E  - Ethernet (cabo no Pi)", CYAN, BLACK);
				scr.Text(4, r++, "W  - Wi-Fi (busca as redes e pede a senha; redes salvas conectam sozinhas)", CYAN, BLACK);
			} else {
				line("Rede:", std::string(net_kind()), CYAN);
				line("Estado:", net_status(), wrong ? RED : WHITE);
				std::string url = net_wifi_is_off() ? "" : net_url();
				if (net_wifi_is_off()) line("Endereco IP:", "-", GRAY);
				else line("Endereco IP:", url.empty() ? "aguardando..." : url.substr(7, url.size() - 8), url.empty() ? YELLOW : GREEN);
				r++;
				if (wrong) {
					scr.Text(2, r++, "O roteador recusou a senha. Aperte P para digitar de novo ou W para escolher outra rede.", RED, BLACK);
					r++;
				}
				if (!url.empty()) {
					scr.Text(2, r++, "No PC ou celular (na mesma rede), abra no navegador:", WHITE, BLACK);
					scr.Text(6, r++, url + "      ou      http://msxpi.local/", YELLOW, BLACK);
					if (!cfg.webPassword.empty()) scr.Text(6, r++, "(usuario: msxpi, senha: a de web_password no msxpi.ini)", GRAY, BLACK);
					r++;
					scr.Text(2, r++, "Na pagina: listar, baixar, enviar (arrastar e soltar), renomear, apagar e editar.", GRAY, BLACK);
				}
				r++;
				char b[160];
				snprintf(b, sizeof b, "conexoes abertas: %u   pedidos: %u   recebido: %s   enviado: %s",
				         g_Conns, g_Requests, fmtBytes(g_BytesIn).c_str(), fmtBytes(g_BytesOut).c_str());
				line("Transferencias:", b);
				if (!g_Last.empty()) line("Ultima:", g_Last);
				r++;
				scr.Text(2, r++, "Com esta tela aberta o MSX fica parado e a transferencia e mais rapida.", GRAY, BLACK);
				scr.Text(2, r++, "Com o MSX rodando a pagina continua funcionando, mais devagar.", GRAY, BLACK);
				scr.Text(2, r++, "Nao mexa pela rede num disco/HD que o MSX esteja usando.", GRAY, BLACK);
			}
			statusLine(scr, msg, msgColor);
			scr.FillRow(scr.Rows() - 1, BLACK);
			scr.Text(0, scr.Rows() - 1, !net_started() ? "E Ethernet   W Wi-Fi   Esc Voltar"
				: g_Wifi && net_wifi_is_off() ? "L Ligar o Wi-Fi   W Escolher rede   N Nao ligar no boot   Esc Voltar"
				: g_Wifi ? "W Escolher rede  P Senha de novo  X Desligar o Wi-Fi  S Ligar no boot  N Nao ligar no boot  Esc Voltar"
				         : "S Ligar a rede sempre no boot   Esc Voltar", CYAN, BLACK);
		}
		int sc = keys.Next();
		if (sc < 0) { idle(); continue; }
		dirty = true;
		if (sc == K_ESC || sc == K_F10) break;
		std::string err;
		if (!net_started() && sc == letter('e')) {
			statusLine(scr, "Ligando a rede Ethernet...", YELLOW);
			cfg.network = "ethernet";
			if (!net_start(cfg, &err) || !err.empty()) { msg = "Erro: " + err; msgColor = RED; }
			else { msg = "Rede ligada. Use S para ligar sempre no boot."; msgColor = GREEN; }
			if (!net_started()) cfg.network = "off";
			continue;
		}
		if (sc == letter('w') && (!net_started() || g_Wifi)) {
			if (!net_wifi_chip_up()) {
				statusLine(scr, "Ligando o Wi-Fi (carregando o firmware, alguns segundos)...", YELLOW);
				cfg.network = "wifi";
				if (!net_start(cfg, &err)) { msg = "Erro: " + err; msgColor = RED; cfg.network = "off"; continue; }
			}
			wifiList(scr, keys, cfg, msg, msgColor);
			keys.Reset();
			continue;
		}
		if (sc == letter('p') && g_Wifi && net_started()) {
			std::string ssid = g_PendSSID.empty() ? net_wifi_ssid() : g_PendSSID;
			if (ssid.empty()) { msg = "Escolha a rede com W."; msgColor = YELLOW; continue; }
			std::string pass;
			if (!askPassword(scr, keys, ssid, pass)) continue;
			if (!net_wifi_connect(cfg, ssid, pass, &err)) { msg = "Erro: " + err; msgColor = RED; }
			else { msg = "Conferindo a senha com o roteador..."; msgColor = YELLOW; }
			continue;
		}
		if (g_Wifi && net_wifi_chip_up() && sc == letter('x') && !net_wifi_is_off()) {
			if (Ask(scr, keys, "Desligar o Wi-Fi? A pagina de arquivos para de funcionar. (S/N)", "sn") != 's') continue;
			net_wifi_off();
			msg = "Wi-Fi desligado. L liga de novo (entra numa rede salva); N tira do boot.";
			msgColor = YELLOW;
			continue;
		}
		if (g_Wifi && net_wifi_is_off() && sc == letter('l')) {
			statusLine(scr, "Ligando o Wi-Fi...", YELLOW);
			if (net_wifi_known_list().empty() && cfg.wifiSSID.empty()) {
				msg = "Nenhuma rede salva: escolha uma com W."; msgColor = YELLOW;
			} else if (!net_wifi_connect(cfg, "", "", &err)) { msg = "Erro: " + err; msgColor = RED; }
			else { msg = "Wi-Fi ligado, entrando numa rede salva..."; msgColor = GREEN; }
			continue;
		}
		if (sc == letter('n') && (net_started() || cfg.network != "off")) {
			bool ok = IniSet(MSXPI_INI, {{"network", "off"}});
			msg = ok ? "Gravado network=off: a rede nao liga mais no boot (as senhas salvas continuam)." : "Erro ao gravar " MSXPI_INI;
			msgColor = ok ? GREEN : RED;
			continue;
		}
		if (net_started() && sc == letter('s')) {
			bool ok = IniSet(MSXPI_INI, {{"network", g_Wifi ? "wifi" : "ethernet"}});
			msg = ok ? std::string("Gravado no msxpi.ini: a rede liga sozinha no proximo boot") +
			           (g_Wifi ? " (redes salvas em /msxpi/user/wifi-redes.txt)" : "")
			         : "Erro ao gravar " MSXPI_INI;
			msgColor = ok ? GREEN : RED;
			continue;
		}
	}
	msxpi_input_flush();
}
