#include "config.h"

#include <cstdio>
#include <cstring>

static std::string trim(const std::string& s)
{
	size_t b = s.find_first_not_of(" \t\r\n");
	if (b == std::string::npos) return {};
	size_t e = s.find_last_not_of(" \t\r\n");
	return s.substr(b, e - b + 1);
}

static std::vector<std::string> splitWords(const std::string& s)
{
	// separa por virgula ou espaco; aspas "..." agrupam (nomes de arquivo com espaco)
	std::vector<std::string> out;
	std::string cur;
	bool quote = false, any = false;
	for (char c : s) {
		if (c == '"') { quote = !quote; any = true; continue; }
		if (!quote && (c == ',' || c == ' ' || c == '\t')) {
			if (any || !cur.empty()) out.push_back(cur);
			cur.clear(); any = false;
			continue;
		}
		cur += c;
	}
	if (any || !cur.empty()) out.push_back(cur);
	return out;
}

bool MSXPiConfig::Load(const char* path)
{
	FILE* f = fopen(path, "r");
	if (!f) return false;
	char line[512];
	while (fgets(line, sizeof(line), f)) {
		std::string l = trim(line);
		if (l.empty() || l[0] == '#' || l[0] == ';' || l[0] == '[') continue;
		auto eq = l.find('=');
		if (eq == std::string::npos) continue;
		std::string key = trim(l.substr(0, eq));
		std::string val = trim(l.substr(eq + 1));
		for (auto& c : key) c = char(tolower((unsigned char)c));
		if (val.size() >= 2 && val.front() == '"' && val.back() == '"' && key != "args" && key != "extensions")
			val = val.substr(1, val.size() - 2);

		if      (key == "machine")    machine = val;
		else if (key == "extensions") extensions = splitWords(val);
		else if (key == "extension")  extensions.push_back(val);
		else if (key == "carta")      carta = val;
		else if (key == "cartb")      cartb = val;
		else if (key == "diska")      diska = val;
		else if (key == "diskb")      diskb = val;
		else if (key == "hda")        hda = val;
		else if (key == "cassette")   cassette = val;
		else if (key == "audio")      audio = val;
		else if (key == "keyboard")   keyboard = val;
		else if (key == "menukey")    menuKey = val;
		else if (key == "emulator")   emulator = val;
		else if (key == "overlay")    overlay = val;
		else if (key == "videosource") videoSource = val;
		else if (key == "sdcache")    sdcache = val;
		else if (key == "network")    network = val;
		else if (key == "wifi_ssid")  wifiSSID = val;
		else if (key == "wifi_password") wifiPassword = val;
		else if (key == "wifi_country")  wifiCountry = val;
		else if (key == "ip")         ip = val;
		else if (key == "netmask")    netmask = val;
		else if (key == "gateway")    gateway = val;
		else if (key == "dns")        dns = val;
		else if (key == "web_password") webPassword = val;
		else if (key == "download_url") { if (!val.empty()) downloadURL = val; }
		else if (key == "args")       { auto w = splitWords(val); extraArgs.insert(extraArgs.end(), w.begin(), w.end()); }
		else if (key == "command")    commands.push_back(val);
	}
	fclose(f);
	return true;
}

bool MSXPiConfig::Save(const char* path) const
{
	FILE* f = fopen(path, "w");
	if (!f) return false;
	fprintf(f, "# MSXPi - configuracao (gerada pelo menu; pode ser editada)\n");
	fprintf(f, "machine=%s\n", machine.c_str());
	std::string ext;
	for (auto& e : extensions) { if (!ext.empty()) ext += ','; ext += e; }
	fprintf(f, "extensions=%s\n", ext.c_str());
	fprintf(f, "carta=%s\ncartb=%s\ndiska=%s\ndiskb=%s\nhda=%s\ncassette=%s\n",
	        carta.c_str(), cartb.c_str(), diska.c_str(), diskb.c_str(), hda.c_str(), cassette.c_str());
	fprintf(f, "audio=%s\nkeyboard=%s\nmenukey=%s\n", audio.c_str(), keyboard.c_str(), menuKey.c_str());
	if (emulator != "menu") fprintf(f, "emulator=%s\n", emulator.c_str());
	fprintf(f, "overlay=%s\n", overlay.c_str());
	if (videoSource != "auto") fprintf(f, "videosource=%s\n", videoSource.c_str());
	if (sdcache != "on") fprintf(f, "sdcache=%s\n", sdcache.c_str());
	if (network != "off") fprintf(f, "network=%s\n", network.c_str());
	if (!wifiSSID.empty()) fprintf(f, "wifi_ssid=%s\nwifi_password=%s\n", wifiSSID.c_str(), wifiPassword.c_str());
	if (wifiCountry != "BR") fprintf(f, "wifi_country=%s\n", wifiCountry.c_str());
	if (ip.empty() && !dns.empty()) fprintf(f, "dns=%s\n", dns.c_str());
	if (!ip.empty()) fprintf(f, "ip=%s\nnetmask=%s\ngateway=%s\ndns=%s\n", ip.c_str(), netmask.c_str(), gateway.c_str(), dns.c_str());
	if (!webPassword.empty()) fprintf(f, "web_password=%s\n", webPassword.c_str());
	if (downloadURL != MSXPI_DOWNLOAD_URL) fprintf(f, "download_url=%s\n", downloadURL.c_str());
	std::string args;
	for (auto& a : extraArgs) { if (!args.empty()) args += ' '; args += a.find(' ') != std::string::npos ? '"' + a + '"' : a; }
	if (!args.empty()) fprintf(f, "args=%s\n", args.c_str());
	for (auto& c : commands) fprintf(f, "command=%s\n", c.c_str());
	fclose(f);
	return true;
}

bool IniSet(const char* path, const std::vector<std::pair<std::string, std::string>>& kv)
{
	std::vector<std::string> lines;
	if (FILE* f = fopen(path, "r")) {
		char buf[1024];
		while (fgets(buf, sizeof buf, f)) {
			std::string l = buf;
			while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
			lines.push_back(l);
		}
		fclose(f);
	}
	auto keyOf = [](const std::string& l, bool commented) -> std::string {
		std::string t = trim(l);
		if (commented) { if (t.empty() || t[0] != '#') return ""; t = trim(t.substr(1)); }
		else if (t.empty() || t[0] == '#' || t[0] == ';') return "";
		size_t eq = t.find('=');
		if (eq == std::string::npos) return "";
		std::string k = trim(t.substr(0, eq));
		for (auto& c : k) c = char(tolower((unsigned char)c));
		return k.find(' ') == std::string::npos ? k : "";
	};
	for (auto& [key, val] : kv) {
		bool done = false;
		for (auto& l : lines) if (keyOf(l, false) == key) { l = key + "=" + val; done = true; break; }
		if (!done) for (auto& l : lines) if (keyOf(l, true) == key) { l = key + "=" + val; done = true; break; }
		if (!done) lines.push_back(key + "=" + val);
	}
	FILE* f = fopen(path, "w");
	if (!f) return false;
	bool ok = true;
	for (auto& l : lines) if (fprintf(f, "%s\n", l.c_str()) < 0) ok = false;
	if (fclose(f) != 0) ok = false;
	return ok;
}
