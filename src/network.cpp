// MSXPi - rede e servidor web de arquivos (ver network.h)
//
// A pilha TCP/IP da Circle roda em tarefas cooperativas (CScheduler). O
// escalonador so e criado quando a rede liga; dai em diante as tarefas de rede
// rodam quando o laco principal cede tempo: net_service() (a cada evento) e
// net_sleep_us() (nas esperas de sincronismo de quadro do emulador). Nenhum
// acesso ao cartao cede a CPU no meio (NO_BUSY_WAIT desligado), entao o FatFs
// nunca e reentrado.
#include "network.h"
#include "dns.h"
#include "config.h"
#include "kernel.h"
#include "input.h"
#include "sdcache.h"
#include "textscreen.h"

#include <circle/net/in.h>
#include <circle/net/ipaddress.h>
#include <circle/net/mdnsdaemon.h>
#include <circle/net/mdnspublisher.h>
#include <circle/net/netsubsystem.h>
#include <circle/net/socket.h>
#include <circle/logger.h>
#include <circle/netdevice.h>
#include <circle/sched/scheduler.h>
#include <circle/sched/task.h>
#include <circle/synchronize.h>
#include <fatfs/ff.h>
#include <wlan/bcm4343.h>
#include <wlan/hostap/wpa_supplicant/wpasupplicant.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "webpage.inc"

using namespace txt;

namespace {

CScheduler*     g_Sched = nullptr;
CNetSubSystem*  g_Net = nullptr;
CBcm4343Device* g_WLAN = nullptr;
CWPASupplicant* g_WPA = nullptr;
bool            g_Wifi = false;
std::string     g_SSID;
std::string     g_WebPassword;
bool            g_Static = false;

// estatisticas mostradas na tela de rede
unsigned  g_Conns = 0, g_Requests = 0;
uint64_t  g_BytesIn = 0, g_BytesOut = 0;
std::string g_Last;

const char* kFirmwareDir = "/msxpi/firmware/";
const char* kWpaConf = "/msxpi/user/wpa_supplicant.conf";

// ---------------------------------------------------------------- utilidades
std::string drivePrefix()
{
	// unidade onde esta a pasta /msxpi (cartao SD ou pendrive)
	FILINFO fi;
	if (f_stat("SD:/msxpi", &fi) == FR_OK) return "SD:";
	if (f_stat("USB:/msxpi", &fi) == FR_OK) return "USB:";
	return "SD:";
}

bool parseIP(const std::string& s, u8 out[4])
{
	unsigned a, b, c, d;
	char extra;
	if (sscanf(s.c_str(), "%u.%u.%u.%u%c", &a, &b, &c, &d, &extra) != 4) return false;
	if (a > 255 || b > 255 || c > 255 || d > 255) return false;
	out[0] = u8(a); out[1] = u8(b); out[2] = u8(c); out[3] = u8(d);
	return true;
}

std::string ipString(const CIPAddress* ip)
{
	if (!ip || ip->IsNull()) return "";
	CString s;
	ip->Format(&s);
	return (const char*)s;
}

std::string hex(const std::string& s)
{
	static const char* d = "0123456789abcdef";
	std::string o;
	for (unsigned char c : s) { o += d[c >> 4]; o += d[c & 15]; }
	return o;
}

// Guarda o log da Circle (mensagens do driver Wi-Fi) em /msxpi/user/wifi.log e
// devolve a ultima linha que parece explicar o erro.
std::string saveWifiLog(const std::string& header)
{
	std::string log = header;
	char buf[1024];
	int n;
	while ((n = CLogger::Get()->Read(buf, sizeof buf - 1, TRUE)) > 0) log.append(buf, size_t(n));
	f_mkdir("/msxpi/user");
	FIL f;
	UINT w = 0;
	if (f_open(&f, "/msxpi/user/wifi.log", FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) {
		f_write(&f, log.data(), UINT(log.size()), &w);
		f_close(&f);
		sdcache_flush();
	}
	std::string last;
	size_t pos = 0;
	while (pos < log.size()) {
		size_t e = log.find('\n', pos);
		std::string l = log.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
		if (l.find("ether4330") != std::string::npos || l.find("File:") != std::string::npos ||
		    l.find("wlan") != std::string::npos || l.find("bcm4343") != std::string::npos ||
		    l.find("rror") != std::string::npos || l.find("can't") != std::string::npos)
			last = l;
		if (e == std::string::npos) break;
		pos = e + 1;
	}
	// tira o carimbo de tempo "00:00:12.34 "
	if (last.size() > 12 && last[2] == ':' && last[5] == ':') last.erase(0, 12);
	return last;
}

// ---------------------------------------------------------------- Wi-Fi
// Redes conhecidas: /msxpi/user/wifi-redes.txt, a mais recente primeiro.
// So entram depois de conectar com sucesso (senha conferida pelo roteador).
struct KnownNet { std::string ssid, pass; };
const char* kKnownFile = "/msxpi/user/wifi-redes.txt";

std::vector<KnownNet> loadKnown()
{
	std::vector<KnownNet> v;
	FILE* f = fopen(kKnownFile, "r");
	if (!f) return v;
	char line[512];
	while (fgets(line, sizeof line, f)) {
		std::string l = line;
		while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
		if (l.compare(0, 5, "rede=") == 0) v.push_back({l.substr(5), ""});
		else if (l.compare(0, 6, "senha=") == 0 && !v.empty()) v.back().pass = l.substr(6);
	}
	fclose(f);
	return v;
}

bool saveKnown(const std::vector<KnownNet>& v)
{
	f_mkdir("/msxpi/user");
	FILE* f = fopen(kKnownFile, "w");
	if (!f) return false;
	fprintf(f, "# Redes Wi-Fi conhecidas do MSXPi (a primeira tem preferencia).\n"
	           "# Gravadas pela tela de Rede depois de conectar; pode editar ou apagar.\n");
	for (auto& n : v) fprintf(f, "\nrede=%s\nsenha=%s\n", n.ssid.c_str(), n.pass.c_str());
	bool ok = fclose(f) == 0;
	sdcache_flush();
	return ok;
}

void rememberNet(const std::string& ssid, const std::string& pass)
{
	auto v = loadKnown();
	v.erase(std::remove_if(v.begin(), v.end(), [&](const KnownNet& n) { return n.ssid == ssid; }), v.end());
	v.insert(v.begin(), {ssid, pass});
	saveKnown(v);
}

bool forgetNet(const std::string& ssid)
{
	auto v = loadKnown();
	size_t n = v.size();
	v.erase(std::remove_if(v.begin(), v.end(), [&](const KnownNet& k) { return k.ssid == ssid; }), v.end());
	return v.size() != n && saveKnown(v);
}

bool validPass(const std::string& p)
{
	if (p.empty()) return true; // rede aberta
	if (p.size() == 64) return p.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
	return p.size() >= 8 && p.size() <= 63;
}

bool writeWpaConf(const std::vector<KnownNet>& nets, const std::string& country, std::string* err)
{
	std::string conf = "# gerado pelo MSXPi (redes de wifi-redes.txt e do msxpi.ini)\n";
	if (!country.empty()) conf += "country=" + country + "\n";
	int prio = int(nets.size());
	for (auto& n : nets) {
		conf += "\nnetwork={\n\tssid=" + hex(n.ssid) + "\n\tscan_ssid=1\n\tpriority=" + std::to_string(prio--) + "\n";
		if (n.pass.empty()) conf += "\tkey_mgmt=NONE\n";
		else if (n.pass.size() == 64 && n.pass.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos)
			conf += "\tpsk=" + n.pass + "\n\tkey_mgmt=WPA-PSK\n";
		else conf += "\tpsk=\"" + n.pass + "\"\n\tkey_mgmt=WPA-PSK\n";
		conf += "}\n";
	}
	f_mkdir("/msxpi/user");
	FIL f;
	UINT n = 0;
	if (f_open(&f, kWpaConf, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK ||
	    f_write(&f, conf.data(), UINT(conf.size()), &n) != FR_OK || n != conf.size()) {
		f_close(&f);
		if (err) *err = std::string("nao foi possivel gravar ") + kWpaConf;
		return false;
	}
	f_close(&f);
	sdcache_flush();
	return true;
}




std::string g_WifiCountry = "BR";
std::string g_PendSSID, g_PendPass;
bool g_PendSave = false;
bool g_ChipUp = false;
uint64_t g_TryStart = 0; // quando comecou a tentativa de conexao atual
bool g_UserDisc = false; // desconectado pelo usuario (X)
bool g_HaveNets = false; // o wpa_supplicant tem alguma rede para tentar
bool g_RadioOff = false; // Wi-Fi desligado pelo usuario (radio do chip em "down")
std::string g_ExtraSSID, g_ExtraPass; // rede do msxpi.ini (wifi_ssid/wifi_password)

// nomes do FatFs estao na pagina de codigo OEM (850); a web usa UTF-8
std::string oemToUtf8(const char* s)
{
	std::u32string u;
	for (; *s; ++s) {
		unsigned char c = (unsigned char)*s;
		u += c < 0x80 ? char32_t(c) : char32_t(ff_oem2uni(c, FF_CODE_PAGE) ? ff_oem2uni(c, FF_CODE_PAGE) : U'?');
	}
	return toUtf8(u);
}

std::string utf8ToOem(const std::string& s)
{
	std::string o;
	for (char32_t c : fromUtf8(s)) {
		if (c < 0x80) o += char(c);
		else { WCHAR w = ff_uni2oem(c, FF_CODE_PAGE); o += w ? char(w) : '_'; }
	}
	return o;
}

std::string urlDecode(const std::string& s)
{
	std::string o;
	for (size_t i = 0; i < s.size(); ++i) {
		if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
			o += char(strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
			i += 2;
		} else if (s[i] == '+') o += ' ';
		else o += s[i];
	}
	return o;
}

std::string jsonStr(const std::string& s)
{
	std::string o = "\"";
	for (unsigned char c : s) {
		if (c == '"' || c == '\\') { o += '\\'; o += char(c); }
		else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
		else o += char(c);
	}
	return o + "\"";
}

// caminho seguro (absoluto, sem "..") em OEM para o FatFs; "" se invalido
std::string safePath(const std::string& utf8)
{
	if (utf8.empty() || utf8[0] != '/' || utf8.find('\\') != std::string::npos) return "";
	std::string out;
	size_t i = 0;
	while (i < utf8.size()) {
		size_t j = utf8.find('/', i + 1);
		std::string seg = utf8.substr(i + 1, j == std::string::npos ? std::string::npos : j - i - 1);
		if (seg == "..") return "";
		if (!seg.empty() && seg != ".") out += "/" + seg;
		if (j == std::string::npos) break;
		i = j;
	}
	if (out.empty()) out = "/";
	return utf8ToOem(out);
}

std::string b64decode(const std::string& in)
{
	auto val = [](char c) -> int {
		if (c >= 'A' && c <= 'Z') return c - 'A';
		if (c >= 'a' && c <= 'z') return c - 'a' + 26;
		if (c >= '0' && c <= '9') return c - '0' + 52;
		if (c == '+') return 62;
		if (c == '/') return 63;
		return -1;
	};
	std::string out;
	int buf = 0, bits = 0;
	for (char c : in) {
		int v = val(c);
		if (v < 0) continue;
		buf = (buf << 6) | v;
		bits += 6;
		if (bits >= 8) { bits -= 8; out += char((buf >> bits) & 0xFF); }
	}
	return out;
}

const char* mimeOf(const std::string& p)
{
	size_t dot = p.rfind('.');
	std::string e = dot == std::string::npos ? "" : p.substr(dot + 1);
	for (auto& c : e) c = char(tolower((unsigned char)c));
	if (e == "html" || e == "htm") return "text/html; charset=utf-8";
	if (e == "png") return "image/png";
	if (e == "jpg" || e == "jpeg") return "image/jpeg";
	static const char* const txt[] = {"xml", "ini", "txt", "md", "tcl", "cfg", "conf", "json", "bat", "log", "csv", "css", "js", "sh", nullptr};
	for (auto t = txt; *t; ++t) if (e == *t) return "text/plain; charset=utf-8";
	return "application/octet-stream";
}

// ---------------------------------------------------------------- HTTP
constexpr unsigned MAX_WORKERS = 6;
constexpr unsigned IO_CHUNK = 32 * 1024;

class HttpWorker : public CTask
{
public:
	explicit HttpWorker(CSocket* s) : CTask(0x10000), sock(s) { ++g_Conns; SetName("http"); }
	~HttpWorker() override { delete sock; --g_Conns; }
	void Run() override;

private:
	bool SendAll(const void* p, size_t n);
	bool Reply(int code, const char* reason, const std::string& body,
	           const char* type = "text/plain; charset=utf-8", const char* extra = "");
	void Handle();
	void ApiList(const std::string& path);
	void ApiInfo();
	void GetFile(const std::string& path, bool download);
	void PutFile(const std::string& path);

	CSocket* sock;
	u8 rx[FRAME_BUFFER_SIZE];
	std::string req, method, target, query, headers;
	size_t contentLength = 0;
	bool hasLength = false;
};

bool HttpWorker::SendAll(const void* p, size_t n)
{
	auto* b = static_cast<const u8*>(p);
	while (n) {
		unsigned chunk = unsigned(n > 8192 ? 8192 : n);
		int r = sock->Send(b, chunk, 0);
		if (r <= 0) return false;
		b += r; n -= size_t(r);
		g_BytesOut += unsigned(r);
	}
	return true;
}

bool HttpWorker::Reply(int code, const char* reason, const std::string& body, const char* type, const char* extra)
{
	char h[512];
	snprintf(h, sizeof h, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %u\r\n"
	         "Cache-Control: no-store\r\nConnection: close\r\n%s\r\n",
	         code, reason, type, unsigned(body.size()), extra);
	if (!SendAll(h, strlen(h))) return false;
	return body.empty() || SendAll(body.data(), body.size());
}

std::string header(const std::string& headers, const char* name)
{
	// procura "\nNome:" sem diferenciar maiusculas
	std::string low = headers, n = std::string("\n") + name + ":";
	for (auto& c : low) c = char(tolower((unsigned char)c));
	for (auto& c : n) c = char(tolower((unsigned char)c));
	size_t p = low.find(n);
	if (p == std::string::npos) return "";
	p += n.size();
	size_t e = headers.find('\r', p);
	std::string v = headers.substr(p, e == std::string::npos ? std::string::npos : e - p);
	while (!v.empty() && v[0] == ' ') v.erase(0, 1);
	return v;
}

std::string param(const std::string& q, const char* name)
{
	std::string key = std::string(name) + "=";
	size_t p = 0;
	while (p < q.size()) {
		size_t e = q.find('&', p);
		std::string kv = q.substr(p, e == std::string::npos ? std::string::npos : e - p);
		if (kv.compare(0, key.size(), key) == 0) return urlDecode(kv.substr(key.size()));
		if (e == std::string::npos) break;
		p = e + 1;
	}
	return "";
}

void HttpWorker::Run()
{
	sock->SetOptionReceiveTimeout(20 * 1000000);
	sock->SetOptionSendTimeout(30 * 1000000);
	// cabecalho
	while (req.find("\r\n\r\n") == std::string::npos) {
		int n = sock->Receive(rx, sizeof rx, 0);
		if (n <= 0 || req.size() > 16384) return; // CTask termina; destrutor fecha
		req.append(reinterpret_cast<char*>(rx), size_t(n));
		g_BytesIn += unsigned(n);
	}
	size_t he = req.find("\r\n\r\n");
	headers = req.substr(0, he + 2);
	req.erase(0, he + 4); // sobra = inicio do corpo
	size_t sp1 = headers.find(' '), sp2 = headers.find(' ', sp1 + 1);
	if (sp1 == std::string::npos || sp2 == std::string::npos) { Reply(400, "Bad Request", "requisicao invalida"); return; }
	method = headers.substr(0, sp1);
	target = headers.substr(sp1 + 1, sp2 - sp1 - 1);
	size_t qm = target.find('?');
	if (qm != std::string::npos) { query = target.substr(qm + 1); target.erase(qm); }
	std::string cl = header(headers, "Content-Length");
	if (!cl.empty()) { hasLength = true; contentLength = size_t(strtoull(cl.c_str(), nullptr, 10)); }
	++g_Requests;
	Handle();
}

void HttpWorker::Handle()
{
	if (!g_WebPassword.empty()) {
		std::string a = header(headers, "Authorization");
		std::string cred = a.compare(0, 6, "Basic ") == 0 ? b64decode(a.substr(6)) : "";
		size_t c = cred.find(':');
		if (c == std::string::npos || cred.substr(c + 1) != g_WebPassword) {
			Reply(401, "Unauthorized", "senha necessaria (usuario: msxpi)", "text/plain; charset=utf-8",
			      "WWW-Authenticate: Basic realm=\"MSXPi\", charset=\"UTF-8\"\r\n");
			return;
		}
	}
	std::string path = urlDecode(target);
	if (method == "GET" && (path == "/" || path == "/index.html")) {
		Reply(200, "OK", kWebPage, "text/html; charset=utf-8");
		return;
	}
	if (method == "GET" && path == "/favicon.ico") { Reply(404, "Not Found", ""); return; }
	if (method == "GET" && path == "/api/ls") { ApiList(param(query, "p")); return; }
	if (method == "GET" && path == "/api/info") { ApiInfo(); return; }
	if (method == "POST" && path == "/api/mkdir") {
		std::string p = safePath(param(query, "p"));
		FRESULT r = p.empty() ? FR_INVALID_NAME : f_mkdir(p.c_str());
		g_Last = "nova pasta " + param(query, "p");
		sdcache_flush();
		Reply(r == FR_OK ? 200 : 500, r == FR_OK ? "OK" : "Error", r == FR_OK ? "" : "erro FatFs " + std::to_string(int(r)));
		return;
	}
	if (method == "POST" && path == "/api/mv") {
		std::string a = safePath(param(query, "from")), b = safePath(param(query, "to"));
		FRESULT r = a.empty() || b.empty() ? FR_INVALID_NAME : f_rename(a.c_str(), b.c_str());
		g_Last = "renomeado " + param(query, "from");
		sdcache_flush();
		Reply(r == FR_OK ? 200 : 500, r == FR_OK ? "OK" : "Error",
		      r == FR_OK ? "" : r == FR_EXIST ? "ja existe um arquivo com esse nome" : "erro FatFs " + std::to_string(int(r)));
		return;
	}
	if (path.compare(0, 4, "/fs/") == 0) {
		std::string p = safePath(path.substr(3));
		if (p.empty() || p == "/") { Reply(400, "Bad Request", "caminho invalido"); return; }
		if (method == "GET") { GetFile(p, !param(query, "dl").empty()); return; }
		if (method == "PUT") { PutFile(p); return; }
		if (method == "DELETE") {
			FRESULT r = f_unlink(p.c_str());
			g_Last = "apagado " + path.substr(3);
			sdcache_flush();
			Reply(r == FR_OK ? 200 : 500, r == FR_OK ? "OK" : "Error",
			      r == FR_OK ? "" : r == FR_DENIED ? "nao foi possivel apagar (pasta nao vazia ou somente leitura)"
			                                       : "erro FatFs " + std::to_string(int(r)));
			return;
		}
	}
	Reply(404, "Not Found", "nao encontrado");
}

void HttpWorker::ApiList(const std::string& p)
{
	std::string path = safePath(p.empty() ? "/" : p);
	DIR d;
	if (path.empty() || f_opendir(&d, path.c_str()) != FR_OK) { Reply(404, "Not Found", "pasta nao encontrada: " + p); return; }
	std::string j = "{\"path\":" + jsonStr(oemToUtf8(path.c_str())) + ",\"entries\":[";
	FILINFO fi;
	bool first = true;
	while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
		if (fi.fattrib & (AM_HID | AM_SYS)) continue;
		if (!strcmp(fi.fname, "System Volume Information")) continue;
		char t[32];
		snprintf(t, sizeof t, "%04u-%02u-%02u %02u:%02u", 1980u + (fi.fdate >> 9), (fi.fdate >> 5) & 15u, fi.fdate & 31u,
		         fi.ftime >> 11, (fi.ftime >> 5) & 63u);
		if (!first) j += ',';
		first = false;
		j += "{\"n\":" + jsonStr(oemToUtf8(fi.fname)) + ",\"d\":" + ((fi.fattrib & AM_DIR) ? "1" : "0") +
		     ",\"s\":" + std::to_string(uint64_t(fi.fsize)) + ",\"t\":\"" + t + "\"}";
	}
	f_closedir(&d);
	j += "]}";
	Reply(200, "OK", j, "application/json");
}

void HttpWorker::ApiInfo()
{
	DWORD freeClust = 0;
	FATFS* fs = nullptr;
	uint64_t freeB = 0, total = 0;
	if (f_getfree("", &freeClust, &fs) == FR_OK && fs) {
		freeB = uint64_t(freeClust) * fs->csize * 512u;
		total = uint64_t(fs->n_fatent - 2) * fs->csize * 512u;
	}
	std::string j = "{\"free\":" + std::to_string(freeB) + ",\"total\":" + std::to_string(total) +
	                ",\"net\":" + jsonStr(std::string(net_kind()) + (g_Wifi ? " (" + g_SSID + ")" : "")) + "}";
	Reply(200, "OK", j, "application/json");
}

void HttpWorker::GetFile(const std::string& path, bool download)
{
	FIL f;
	FRESULT r = f_open(&f, path.c_str(), FA_READ);
	if (r != FR_OK) { Reply(404, "Not Found", "arquivo nao encontrado"); return; }
	uint64_t size = f_size(&f);
	std::string name = oemToUtf8(path.substr(path.rfind('/') + 1).c_str());
	std::string disp;
	if (download) {
		std::string ascii;
		for (char c : name) ascii += (c == '"' || (unsigned char)c >= 0x80) ? '_' : c;
		disp = "Content-Disposition: attachment; filename=\"" + ascii + "\"\r\n";
	}
	char h[700];
	snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %llu\r\n"
	         "Cache-Control: no-store\r\nConnection: close\r\n%s\r\n",
	         download ? "application/octet-stream" : mimeOf(path), (unsigned long long)size, disp.c_str());
	g_Last = "baixando " + name;
	if (!SendAll(h, strlen(h))) { f_close(&f); return; }
	auto* buf = new u8[IO_CHUNK];
	uint64_t left = size;
	while (left) {
		UINT got = 0;
		if (f_read(&f, buf, IO_CHUNK, &got) != FR_OK || got == 0) break;
		if (!SendAll(buf, got)) break;
		left -= got;
	}
	delete[] buf;
	f_close(&f);
	if (!left) g_Last = "baixado " + name;
}

void HttpWorker::PutFile(const std::string& path)
{
	std::string name = oemToUtf8(path.substr(path.rfind('/') + 1).c_str());
	if (!hasLength) { Reply(411, "Length Required", "Content-Length necessario"); return; }
	if (header(headers, "Expect").find("100") != std::string::npos) {
		const char* c = "HTTP/1.1 100 Continue\r\n\r\n";
		SendAll(c, strlen(c));
	}
	// grava num temporario e troca no fim (nao deixa arquivo pela metade)
	std::string tmp = path + ".~up";
	FIL f;
	FRESULT r = f_open(&f, tmp.c_str(), FA_WRITE | FA_CREATE_ALWAYS);
	if (r != FR_OK) {
		Reply(500, "Error", r == FR_NO_PATH ? "pasta nao existe" : "nao foi possivel criar o arquivo (erro " + std::to_string(int(r)) + ")");
		return;
	}
	auto* buf = new u8[IO_CHUNK];
	size_t fill = 0, done = 0;
	bool ok = true;
	auto flush = [&]() {
		if (!fill) return true;
		UINT put = 0;
		if (f_write(&f, buf, UINT(fill), &put) != FR_OK || put != fill) return false;
		fill = 0;
		return true;
	};
	// parte do corpo que veio junto com o cabecalho
	size_t pre = std::min(req.size(), contentLength);
	memcpy(buf, req.data(), pre);
	fill = pre; done = pre;
	g_Last = "recebendo " + name;
	while (ok && done < contentLength) {
		int n = sock->Receive(rx, sizeof rx, 0);
		if (n <= 0) { ok = false; break; }
		g_BytesIn += unsigned(n);
		size_t take = std::min(size_t(n), contentLength - done);
		if (fill + take > IO_CHUNK) ok = flush();
		memcpy(buf + fill, rx, take);
		fill += take; done += take;
	}
	if (ok) ok = flush();
	delete[] buf;
	if (ok) ok = f_truncate(&f) == FR_OK;
	FRESULT rc = f_close(&f);
	ok = ok && rc == FR_OK;
	if (!ok) {
		f_unlink(tmp.c_str());
		sdcache_flush();
		g_Last = "falhou: " + name;
		Reply(500, "Error", done < contentLength ? "conexao interrompida" : "erro de gravacao (cartao cheio?)");
		return;
	}
	FRESULT ru = f_unlink(path.c_str());
	if (ru != FR_OK && ru != FR_NO_FILE) { f_unlink(tmp.c_str()); Reply(500, "Error", "nao foi possivel substituir (arquivo em uso ou somente leitura?)"); return; }
	r = f_rename(tmp.c_str(), path.c_str());
	sdcache_flush();
	g_Last = "recebido " + name + " (" + std::to_string(done) + " bytes)";
	Reply(r == FR_OK ? 200 : 500, r == FR_OK ? "OK" : "Error", r == FR_OK ? "ok" : "erro ao renomear");
}

class HttpListener : public CTask
{
public:
	HttpListener() { SetName("httpd"); }
	void Run() override
	{
		while (!g_Net->IsRunning()) CScheduler::Get()->MsSleep(100);
		// nome msxpi.local na rede (mDNS) e anuncio do servico web
		CmDNSDaemon::Get();
		auto* pub = new CmDNSPublisher(g_Net);
		static const char* txt[] = {"path=/", nullptr};
		pub->PublishService("MSXPi", "_http._tcp", 80, txt);

		CSocket listen(g_Net, IPPROTO_TCP);
		if (listen.Bind(80) < 0 || listen.Listen(MAX_WORKERS) < 0) { g_Last = "erro: porta 80 indisponivel"; return; }
		for (;;) {
			CIPAddress ip;
			u16 port;
			CSocket* c = listen.Accept(&ip, &port);
			if (!c) { CScheduler::Get()->MsSleep(50); continue; }
			if (g_Conns >= MAX_WORKERS) { delete c; continue; }
			new HttpWorker(c);
		}
	}
};

} // namespace

// ---------------------------------------------------------------- API
extern "C" int msxpi_wpa_wrong_key;
int wpa_supplicant_state(void);
int wpa_supplicant_current_ssid(char* buf, int size);
int wpa_supplicant_msxpi_request(int req);
unsigned wpa_supplicant_scan_seq(void);
struct msxpi_ap { char ssid[33]; int level; int freq; int sec; };
int wpa_supplicant_scan_results(msxpi_ap* out, int max);
enum { REQ_SCAN = 1, REQ_RECONFIGURE = 2, REQ_DISCONNECT = 4 };

namespace {
enum { WS_DISCONNECTED, WS_IFDISABLED, WS_INACTIVE, WS_SCANNING, WS_AUTHENTICATING, WS_ASSOCIATING,
       WS_ASSOCIATED, WS_4WAY, WS_GROUP, WS_COMPLETED };

bool ensureNet(bool wifi, const MSXPiConfig& cfg, std::string* err)
{
	if (g_Net) return true;
	u8 ip[4], mask[4], gw[4], dns[4];
	g_Static = parseIP(cfg.ip, ip);
	if (g_Static) {
		if (!parseIP(cfg.netmask, mask)) { mask[0] = mask[1] = mask[2] = 255; mask[3] = 0; }
		if (!parseIP(cfg.gateway, gw)) { memcpy(gw, ip, 4); gw[3] = 1; }
		if (!parseIP(cfg.dns, dns)) memcpy(dns, gw, 4);
	}
	g_Net = new CNetSubSystem(g_Static ? ip : nullptr, g_Static ? mask : nullptr, g_Static ? gw : nullptr,
	                          g_Static ? dns : nullptr, "msxpi", wifi ? NetDeviceTypeWLAN : NetDeviceTypeEthernet);
	g_Wifi = wifi;
	dns_set_preferred(cfg.dns);
	g_WebPassword = cfg.webPassword;
	if (!g_Net->Initialize(FALSE)) { if (err) *err = "nao foi possivel iniciar a rede"; return false; }
	new HttpListener;
	return true;
}

std::vector<KnownNet> allKnown()
{
	auto v = loadKnown();
	if (!g_ExtraSSID.empty() && std::none_of(v.begin(), v.end(), [](const KnownNet& n) { return n.ssid == g_ExtraSSID; }))
		v.push_back({g_ExtraSSID, g_ExtraPass});
	return v;
}

// Liga o radio de novo depois do "desligar Wi-Fi"
void radioOn()
{
	if (g_RadioOff && g_WLAN) { g_WLAN->Control("up"); g_RadioOff = false; }
}

// Grava a configuracao (rede escolhida na frente das conhecidas) e faz o
// wpa_supplicant usar. Ele e iniciado uma unica vez e nunca e parado: parar e
// reiniciar travava o Pi. As trocas sao pedidas a ele (RECONFIGURE).
bool startWpa(const std::string& ssid, const std::string& pass, bool connect, std::string* err)
{
	auto nets = allKnown();
	if (!ssid.empty()) {
		nets.erase(std::remove_if(nets.begin(), nets.end(), [&](const KnownNet& n) { return n.ssid == ssid; }), nets.end());
		nets.insert(nets.begin(), {ssid, pass});
	}
	if (connect && nets.empty()) { if (err) *err = "nenhuma rede conhecida: escolha uma na lista"; return false; }
	if (!writeWpaConf(nets, g_WifiCountry, err)) return false;
	g_HaveNets = !nets.empty();
	msxpi_wpa_wrong_key = 0;
	g_TryStart = nowMs();
	if (connect) {
		radioOn();
		g_UserDisc = false;
		g_SSID = ssid;
		g_PendSSID = ssid; g_PendPass = pass; g_PendSave = !ssid.empty();
	}
	if (!g_WPA) {
		static std::string conf;
		conf = drivePrefix() + kWpaConf;
		g_WPA = new CWPASupplicant(conf.c_str());
		if (!g_WPA->Initialize()) { if (err) *err = "wpa_supplicant nao iniciou"; return false; }
		return true;
	}
	if (connect) wpa_supplicant_msxpi_request(REQ_RECONFIGURE);
	return true;
}

bool wifiChip(std::string* err)
{
	if (g_ChipUp) return true;
	if (g_WLAN) { if (err) *err = "o chip Wi-Fi falhou neste boot; reinicie o Pi"; return false; }
	if (!g_Sched) g_Sched = new CScheduler;
	static std::string fw;
	fw = drivePrefix() + kFirmwareDir;
	static const char* const need[] = {"brcmfmac43455-sdio.bin", "brcmfmac43455-sdio.txt", nullptr};
	for (auto p = need; *p; ++p) {
		FILINFO fi;
		FRESULT r = f_stat((fw + *p).c_str(), &fi);
		if (r != FR_OK) {
			if (err) *err = "falta " + fw + *p + " (FatFs " + std::to_string(int(r)) + ")";
			saveWifiLog("MSXPi: " + (err ? *err : std::string()) + "\n");
			return false;
		}
	}
	char tmp[256];
	while (CLogger::Get()->Read(tmp, sizeof tmp, TRUE) > 0) {} // descarta o log anterior
	g_WLAN = new CBcm4343Device(fw.c_str());
	bool ok = g_WLAN->Initialize();
	std::string why = saveWifiLog(std::string("MSXPi: Wi-Fi, firmware em ") + fw + (ok ? " (ok)\n" : " (falhou)\n"));
	if (!ok) {
		if (err) *err = "o chip Wi-Fi nao iniciou: " + (why.empty() ? std::string("sem detalhes") : why) + "  (log em /msxpi/user/wifi.log)";
		return false;
	}
	g_ChipUp = true;
	return true;
}

// A senha so e dada como errada depois de 2 recusas seguidas: a primeira
// tentativa as vezes falha e a seguinte conecta.
constexpr int kWrongKeyMin = 2;

void wifiPoll()
{
	if (g_WPA && wpa_supplicant_state() == WS_COMPLETED) msxpi_wpa_wrong_key = 0;
	if (g_PendSave && g_WPA && wpa_supplicant_state() == WS_COMPLETED) {
		g_PendSave = false;
		rememberNet(g_PendSSID, g_PendPass);
	}
}

std::string currentSSID()
{
	char b[40];
	if (g_WPA && wpa_supplicant_current_ssid(b, sizeof b) > 0) return b;
	return g_SSID;
}

} // namespace

bool net_started() { return g_Net != nullptr; }
const char* net_kind() { return !g_Net ? "" : g_Wifi ? "Wi-Fi" : "Ethernet"; }

bool net_start(const MSXPiConfig& cfg, std::string* err)
{
	std::string mode = cfg.network;
	for (auto& c : mode) c = char(tolower((unsigned char)c));
	bool wifi = mode == "wifi" || mode == "wi-fi" || mode == "wlan";
	if (!wifi && mode != "ethernet" && mode != "eth" && mode != "on") { if (err) *err = "network=" + cfg.network + " (use ethernet ou wifi)"; return false; }
	if (g_Net) {
		if (wifi != g_Wifi) { if (err) *err = "trocar entre Ethernet e Wi-Fi exige reiniciar o Pi"; return false; }
		return true;
	}
	if (!g_Sched) g_Sched = new CScheduler;
	g_ExtraSSID = cfg.wifiSSID;
	g_ExtraPass = cfg.wifiPassword;
	if (!cfg.wifiCountry.empty()) g_WifiCountry = cfg.wifiCountry;
	if (wifi) {
		if (!wifiChip(err)) return false;
		if (!ensureNet(true, cfg, err)) return true;
		startWpa("", "", false, err); // com redes conhecidas, conecta sozinho
		return true;
	}
	ensureNet(false, cfg, err);
	return true;
}

// ---- busca e conexao (usadas pela tela)
std::vector<WifiAp> net_wifi_scan()
{
	std::vector<WifiAp> out;
	if (!g_ChipUp || !g_WPA) return out;
	radioOn();
	// a busca e feita pelo proprio wpa_supplicant (que continua conectado)
	unsigned seq = wpa_supplicant_scan_seq();
	wpa_supplicant_msxpi_request(REQ_SCAN);
	uint64_t end = nowMs() + 10000;
	while (nowMs() < end && wpa_supplicant_scan_seq() == seq) { msxpi_platform_poll(); g_Sched->MsSleep(50); }
	static msxpi_ap aps[64];
	int n = wpa_supplicant_scan_results(aps, 64);
	auto known = allKnown();
	static const char* const secName[] = {"aberta", "WEP", "WPA", "WPA2", "WPA2/WPA3", "WPA3 (nao suportado)"};
	for (int i = 0; i < n; ++i) {
		std::string ssid = aps[i].ssid;
		int f = aps[i].freq;
		int ch = f == 2484 ? 14 : f < 3000 ? (f - 2407) / 5 : (f - 5000) / 5;
		bool isKnown = std::any_of(known.begin(), known.end(), [&](const KnownNet& k) { return k.ssid == ssid; });
		auto it = std::find_if(out.begin(), out.end(), [&](const WifiAp& a) { return a.ssid == ssid; });
		if (it == out.end()) out.push_back({ssid, aps[i].level, ch, secName[aps[i].sec % 6], isKnown});
		else if (aps[i].level > it->rssi) { it->rssi = aps[i].level; it->channel = ch; }
	}
	std::sort(out.begin(), out.end(), [](const WifiAp& a, const WifiAp& b) {
		if (a.known != b.known) return a.known;
		return a.rssi > b.rssi;
	});
	return out;
}

bool net_wifi_connect(const MSXPiConfig& cfg, const std::string& ssid, const std::string& pass, std::string* err)
{
	if (!wifiChip(err)) return false;
	if (!ensureNet(true, cfg, err)) return false;
	return startWpa(ssid, pass, true, err);
}

bool net_wifi_known(const std::string& ssid, std::string* pass)
{
	for (auto& n : allKnown()) if (n.ssid == ssid) { if (pass) *pass = n.pass; return true; }
	return false;
}

void net_service()
{
	if (!g_Sched || CurrentExecutionLevel() != TASK_LEVEL) return;
	g_Sched->Yield();
	static uint64_t last = 0;
	uint64_t t = nowMs();
	if (t - last > 1000) { last = t; wifiPoll(); }
}

bool net_sleep_us(unsigned us)
{
	if (!g_Sched || CurrentExecutionLevel() != TASK_LEVEL) return false;
	g_Sched->usSleep(us);
	return true;
}

std::string net_mac()
{
	CNetDevice* dev = CNetDevice::GetNetDevice(g_Wifi ? NetDeviceTypeWLAN : NetDeviceTypeEthernet);
	if (!dev || !dev->GetMACAddress()) return "?";
	CString s;
	dev->GetMACAddress()->Format(&s);
	return static_cast<const char*>(s);
}

std::string net_url()
{
	if (!g_Net || !g_Net->IsRunning()) return "";
	return "http://" + ipString(g_Net->GetConfig()->GetIPAddress()) + "/";
}

std::string net_status()
{
	if (g_RadioOff) return "Wi-Fi DESLIGADO (radio parado)";
	if (!g_Net) return g_ChipUp ? "Wi-Fi ligado, nenhuma rede escolhida" : "desligada";
	std::string s;
	CNetDevice* dev = CNetDevice::GetNetDevice(g_Wifi ? NetDeviceTypeWLAN : NetDeviceTypeEthernet);
	bool link;
	if (g_Wifi) {
		int st = g_WPA ? wpa_supplicant_state() : -1;
		std::string name = currentSSID();
		std::string q = name.empty() ? "uma rede salva" : "\"" + name + "\"";
		bool slow = nowMs() - g_TryStart > 30000;
		link = st == WS_COMPLETED;
		if (!g_WPA || !g_HaveNets) s = "nenhuma rede escolhida (W para escolher)";
		else if (g_UserDisc) s = "desconectado (L conecta de novo)";
		else if (st == WS_COMPLETED) s = "conectado a " + q;
		else if (msxpi_wpa_wrong_key >= kWrongKeyMin) s = "SENHA INCORRETA para " + q + " (o roteador recusou)";
		else if (st == WS_4WAY || st == WS_GROUP) s = "conferindo a senha com " + q + "...";
		else if (st == WS_ASSOCIATING || st == WS_ASSOCIATED || st == WS_AUTHENTICATING) s = "conectando a " + q + "...";
		else if (slow) s = name.empty() ? "nenhuma rede salva ao alcance (W para escolher)" : q + " nao encontrada (fora de alcance?)";
		else s = name.empty() ? "procurando as redes salvas..." : "procurando " + q + "...";
	} else {
		link = dev && dev->IsLinkUp();
		if (!dev) s = "adaptador Ethernet nao encontrado";
		else if (!link) s = "sem cabo de rede (ou sem sinal)";
		else s = "cabo conectado";
	}
	if (g_Net->IsRunning()) s += g_Static ? ", IP fixo" : ", IP obtido por DHCP";
	else if (link) s += ", pedindo IP (DHCP)...";
	return s;
}

void net_wifi_off()
{
	if (!g_ChipUp) return;
	g_PendSave = false;
	if (g_WPA) { // desconecta e para de buscar redes...
		wpa_supplicant_msxpi_request(REQ_DISCONNECT);
		uint64_t end = nowMs() + 1500;
		while (nowMs() < end) { msxpi_platform_poll(); g_Sched->MsSleep(50); }
	}
	g_WLAN->Control("down"); // ...e para o radio: nada mais e transmitido
	g_RadioOff = true;
	g_UserDisc = true;
	msxpi_wpa_wrong_key = 0;
}
bool net_wifi_is_off() { return g_RadioOff; }

int net_wifi_wrong_key() { return g_WPA && !g_UserDisc && msxpi_wpa_wrong_key >= kWrongKeyMin ? msxpi_wpa_wrong_key : 0; }
bool net_wifi_connected() { return g_WPA && wpa_supplicant_state() == WS_COMPLETED; }
bool net_wifi_chip_up() { return g_ChipUp; }
std::string net_wifi_ssid() { return currentSSID(); }
bool net_wifi_forget(const std::string& ssid) { return forgetNet(ssid); }
std::vector<std::string> net_wifi_known_list() { std::vector<std::string> v; for (auto& n : loadKnown()) v.push_back(n.ssid); return v; }

#include "netscreen.inc"
