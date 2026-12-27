// MSXPi - cliente HTTP/HTTPS (ver http.h)
#include "http.h"
#include <circle/logger.h>
#include "dns.h"
#include "input.h"
#include "kernel.h"
#include "network.h"
#include "sdcache.h"
#include "textscreen.h"

#include <circle/bcmrandom.h>
#include <circle/net/in.h>
#include <circle/net/netsubsystem.h>
#include <circle/net/socket.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/entropy_poll.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <fatfs/ff.h>
#include <zlib.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <set>

extern volatile unsigned msxpi_net_tx_start, msxpi_net_rounds, msxpi_net_tx_frames, msxpi_net_rx_frames; // netdevlayer.cpp (idem)
extern int (*msxpi_tcp_connect_poll)(void); // tcpconnection.cpp (patch do Circle)
extern "C" const unsigned char msxpi_cacert[], msxpi_cacert_end[];

// numeros aleatorios do hardware do Pi para as chaves da conexao
extern "C" int mbedtls_hardware_poll(void*, unsigned char* out, size_t len, size_t* olen)
{
	static CBcmRandomNumberGenerator rng;
	for (size_t i = 0; i < len; i += 4) {
		u32 v = rng.GetNumber();
		memcpy(out + i, &v, std::min<size_t>(4, len - i));
	}
	*olen = len;
	return 0;
}

namespace {

constexpr uint64_t kTimeoutMs = 30000;   // sem receber nada
constexpr int kMaxRedirects = 5;
constexpr uint64_t kConnectMs = 8000;    // servidor que nao atende, por tentativa
constexpr int kConnectTries = 2;

std::string g_Stage;
void stage(const std::string& s) { g_Stage = s; http_log(s); }

std::function<bool()> g_ConnectPoll;
int connectPoll() { return g_ConnectPoll && g_ConnectPoll() ? 1 : 0; }

std::string ipText(const CIPAddress* a)
{
	char b[20]; const u8* p = a->Get();
	snprintf(b, sizeof b, "%u.%u.%u.%u", p[0], p[1], p[2], p[3]);
	return b;
}

std::set<std::string> g_Trusted;

std::string lowerStr(std::string s) { for (auto& c : s) c = char(tolower((unsigned char)c)); return s; }

struct TlsGlobal {
	mbedtls_entropy_context entropy;
	mbedtls_ctr_drbg_context drbg;
	mbedtls_x509_crt ca;
	bool ok = false;
	TlsGlobal()
	{
		mbedtls_entropy_init(&entropy);
		mbedtls_ctr_drbg_init(&drbg);
		mbedtls_x509_crt_init(&ca);
		static const unsigned char pers[] = "msxpi-https";
		ok = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy, pers, sizeof pers - 1) == 0;
		// resultado > 0: alguns certificados do pacote foram ignorados
		if (ok) ok = mbedtls_x509_crt_parse(&ca, msxpi_cacert, size_t(msxpi_cacert_end - msxpi_cacert)) >= 0;
	}
};

class Conn
{
public:
	Conn(const HttpRequest& rq, HttpReply& re) : rq(rq), re(re) {}
	~Conn()
	{
		if (tls) {
			if (shaken) mbedtls_ssl_close_notify(&ssl);
			mbedtls_ssl_free(&ssl);
			mbedtls_ssl_config_free(&conf);
		}
		delete sock;
	}
	bool Open(const Url& u);
	bool Send(const std::string& s);
	// >0 bytes, 0 = fim da conexao, <0 = erro (re.error preenchido)
	int Read(uint8_t* p, size_t n);

private:
	int RawRead(uint8_t* p, size_t n);
	int TcpConnect(CNetSubSystem* net, const CIPAddress& ip, unsigned port, uint64_t ms);
	bool Fail(const std::string& e) { if (re.error.empty()) re.error = e; return false; }
	static int BioSend(void* c, const unsigned char* p, size_t n)
	{
		int r = static_cast<Conn*>(c)->sock->Send(p, unsigned(std::min<size_t>(n, 8192)), 0);
		return r > 0 ? r : -0x004E; // MBEDTLS_ERR_NET_SEND_FAILED
	}
	static int BioRecv(void* c, unsigned char* p, size_t n)
	{
		int r = static_cast<Conn*>(c)->RawRead(p, n);
		return r >= 0 ? r : -0x004C; // MBEDTLS_ERR_NET_RECV_FAILED
	}

	const HttpRequest& rq;
	HttpReply& re;
	CSocket* sock = nullptr;
	bool tls = false, shaken = false;
	mbedtls_ssl_context ssl;
	mbedtls_ssl_config conf;
	u8 rx[FRAME_BUFFER_SIZE];
	unsigned rxPos = 0, rxLen = 0;
};

int Conn::RawRead(uint8_t* p, size_t n)
{
	if (rxPos == rxLen) {
		uint64_t end = txt::nowMs() + kTimeoutMs, report = txt::nowMs() + 3000;
		unsigned r0 = msxpi_net_rounds, t0 = msxpi_net_tx_frames, x0 = msxpi_net_rx_frames;
		for (;;) {
			if (txt::nowMs() > report) {
				report += 5000;
				http_log(std::string("  sem resposta; rede: ") + (msxpi_net_tx_start ? "PRESA no envio" : "livre") +
				         ", ciclos " + std::to_string(msxpi_net_rounds - r0) + ", enviados " + std::to_string(msxpi_net_tx_frames - t0) +
				         ", recebidos " + std::to_string(msxpi_net_rx_frames - x0));
			}
			int r = sock->Receive(rx, sizeof rx, MSG_DONTWAIT);
			if (r < 0) return 0; // o outro lado fechou
			if (r > 0) { rxPos = 0; rxLen = unsigned(r); break; }
			if (rq.poll && !rq.poll(re.done, re.total)) { re.cancelled = true; Fail("cancelado"); return -1; }
			if (txt::nowMs() > end) { Fail("o servidor parou de responder"); return -1; }
			msxpi_platform_poll();
			net_sleep_us(1000);
		}
	}
	unsigned k = unsigned(std::min<size_t>(n, rxLen - rxPos));
	memcpy(p, rx + rxPos, k);
	rxPos += k;
	return int(k);
}

// Abre sock; devolve o erro do Circle (<0) ou 0
int Conn::TcpConnect(CNetSubSystem* net, const CIPAddress& ip, unsigned port, uint64_t ms)
{
	delete sock;
	sock = new CSocket(net, IPPROTO_TCP);
	sock->SetOptionSendTimeout(30 * 1000000);
	uint64_t t0 = txt::nowMs();
	unsigned tx = msxpi_net_tx_frames, rx = msxpi_net_rx_frames;
	g_ConnectPoll = [&] {
		msxpi_platform_poll();
		if (rq.poll && !rq.poll(re.done, re.total)) { re.cancelled = true; return false; }
		return txt::nowMs() - t0 < ms;
	};
	msxpi_tcp_connect_poll = connectPoll;
	int r = sock->Connect(ip, u16(port));
	msxpi_tcp_connect_poll = nullptr;
	g_ConnectPoll = nullptr;
	http_log("  " + ipText(&ip) + ":" + std::to_string(port) + (r >= 0 ? " atendeu" : " falhou, erro " + std::to_string(r)) +
	         " em " + std::to_string(txt::nowMs() - t0) + " ms; quadros enviados " + std::to_string(msxpi_net_tx_frames - tx) +
	         ", recebidos " + std::to_string(msxpi_net_rx_frames - rx) + (msxpi_net_tx_start ? ", PRESA no envio" : ""));
	return r;
}

bool Conn::Open(const Url& u)
{
	CNetSubSystem* net = CNetSubSystem::Get();
	if (!net_started() || !net || !net->IsRunning()) return Fail("a rede nao esta ligada");
	CIPAddress ip;
	CNetConfig* nc = net->GetConfig();
	http_log("rede: IP " + ipText(nc->GetIPAddress()) + ", roteador " + ipText(nc->GetDefaultGateway()) + ", DNS " + ipText(nc->GetDNSServer()));
	stage("procurando o endereco de " + u.host);
	std::string e;
	if (!dns_resolve(u.host, &ip, &e, [&] { return !rq.poll || rq.poll(re.done, re.total); })) {
		if (e == "cancelado") re.cancelled = true;
		re.noRetry = true;
		return Fail(e);
	}
	uint64_t t0 = txt::nowMs();
	int cr = -1;
	for (int n = 1; n <= (rq.quick ? 1 : kConnectTries) && cr < 0 && !re.cancelled; n++) { // porta de saida nova a cada tentativa
		stage("conectando a " + ipText(&ip) + ":" + std::to_string(u.port) + (n > 1 ? ", tentativa " + std::to_string(n) : ""));
		cr = TcpConnect(net, ip, u.port, kConnectMs);
	}
	if (cr < 0) {
		dns_forget(u.host);
		re.noRetry = true;
		if (re.cancelled) return Fail("cancelado");
		// separa "site fora do ar" de "Pi sem saida para a internet"
		if (rq.quick) return Fail(u.host + " nao atendeu");
		static const u8 probe[] = {1, 1, 1, 1};
		stage("testando a internet");
		int pr = TcpConnect(net, CIPAddress(probe), 443, 5000);
		if (re.cancelled) return Fail("cancelado");
		if (pr < 0) return Fail("o Pi (" + ipText(nc->GetIPAddress()) + ") nao sai para a internet pelo roteador " + ipText(nc->GetDefaultGateway()));
		return Fail("a internet funciona, mas " + u.host + " (" + ipText(&ip) + ") nao atendeu");
	}
	http_log("conectado em " + std::to_string(txt::nowMs() - t0) + " ms");
	if (!u.https) return true;

	stage("preparando a conexao segura");
	static TlsGlobal* g = nullptr;
	if (!g) g = new TlsGlobal;
	if (!g->ok) return Fail("falha ao preparar o HTTPS");
	tls = true;
	mbedtls_ssl_init(&ssl);
	mbedtls_ssl_config_init(&conf);
	int r = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
	if (r == 0) {
		// o certificado e sempre conferido; a decisao fica para depois do aperto de maos
		mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_OPTIONAL);
		mbedtls_ssl_conf_ca_chain(&conf, &g->ca, nullptr);
		mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &g->drbg);
		r = mbedtls_ssl_setup(&ssl, &conf);
	}
	if (r == 0) r = mbedtls_ssl_set_hostname(&ssl, u.host.c_str());
	if (r == 0) {
		stage("negociando a conexao segura");
		mbedtls_ssl_set_bio(&ssl, this, BioSend, BioRecv, nullptr);
		do r = mbedtls_ssl_handshake(&ssl);
		while (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE);
	}
	if (r != 0) {
		char b[80];
		snprintf(b, sizeof b, "conexao segura recusada por %.40s (TLS -0x%04x)", u.host.c_str(), unsigned(-r));
		return Fail(b);
	}
	shaken = true;
	http_log(std::string("conexao segura ok: ") + mbedtls_ssl_get_ciphersuite(&ssl));
	if (mbedtls_ssl_get_verify_result(&ssl) != 0 && !g_Trusted.count(u.host)) {
		re.badCert = true;
		re.certHost = u.host;
		return Fail("o certificado de " + u.host + " nao e reconhecido");
	}
	return true;
}

bool Conn::Send(const std::string& s)
{
	stage("esperando a resposta");
	size_t off = 0;
	while (off < s.size()) {
		auto* p = reinterpret_cast<const unsigned char*>(s.data()) + off;
		int r = tls ? mbedtls_ssl_write(&ssl, p, s.size() - off) : BioSend(this, p, s.size() - off);
		if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
		if (r <= 0) return Fail("erro ao enviar o pedido");
		off += size_t(r);
	}
	return true;
}

int Conn::Read(uint8_t* p, size_t n)
{
	if (!tls) return RawRead(p, n);
	for (;;) {
		int r = mbedtls_ssl_read(&ssl, p, n);
		if (r > 0) return r;
		if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
		if (r == 0 || r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == MBEDTLS_ERR_SSL_CONN_EOF) return 0;
		char b[48];
		snprintf(b, sizeof b, "erro na conexao segura (TLS -0x%04x)", unsigned(-r));
		Fail(b);
		return -1;
	}
}

// valor do cabecalho 'name' (minusculas); hd tem as linhas terminadas em \n
std::string headerOf(const std::string& hd, const std::string& name)
{
	size_t p = 0;
	while (p < hd.size()) {
		size_t e = hd.find('\n', p);
		if (e == std::string::npos) e = hd.size();
		std::string l = hd.substr(p, e - p);
		p = e + 1;
		size_t c = l.find(':');
		if (c == std::string::npos || lowerStr(l.substr(0, c)) != name) continue;
		size_t a = l.find_first_not_of(" \t", c + 1), b = l.find_last_not_of(" \t\r");
		return a == std::string::npos ? "" : l.substr(a, b - a + 1);
	}
	return "";
}

// Um pedido. Devolve o endereco do redirecionamento em 'next' (se houver).
bool one(const HttpRequest& rq, HttpReply& re, std::string& next)
{
	auto fail = [&](const std::string& e) { if (re.error.empty()) re.error = e; return false; };
	Url u;
	if (!u.Parse(re.url)) return fail("endereco invalido: " + re.url);
	auto conn = std::make_unique<Conn>(rq, re);
	if (!conn->Open(u)) return false;
	bool defPort = u.port == (u.https ? 443u : 80u);
	if (!conn->Send((rq.isPost ? "POST " : "GET ") + u.path + " HTTP/1.1\r\nHost: " + u.host + (defPort ? "" : ":" + std::to_string(u.port)) +
	                "\r\nUser-Agent: MSXPi/1.0\r\nAccept: */*\r\nAccept-Encoding: " + (rq.gzip ? "gzip" : "identity") +
	                (rq.isPost ? "\r\nContent-Type: application/x-www-form-urlencoded\r\nContent-Length: " + std::to_string(rq.post.size()) : "") +
	                "\r\nConnection: close\r\n\r\n" + (rq.isPost ? rq.post : ""))) return false;

	static uint8_t buf[16384]; // um pedido por vez
	size_t pos = 0, len = 0;
	bool eof = false;
	auto fill = [&]() -> bool { // garante dados em buf; false no fim ou erro
		if (pos < len) return true;
		if (eof) return false;
		int r = conn->Read(buf, sizeof buf);
		if (r <= 0) { eof = true; return false; }
		pos = 0; len = size_t(r);
		return true;
	};
	auto line = [&](std::string& l) -> bool {
		l.clear();
		while (fill()) {
			char c = char(buf[pos++]);
			if (c == '\n') { if (!l.empty() && l.back() == '\r') l.pop_back(); return true; }
			if (l.size() > 8192) return false;
			l += c;
		}
		return false;
	};

	std::string l, hd;
	if (!line(l) || l.compare(0, 5, "HTTP/") != 0) return fail(l.empty() ? "o servidor fechou a conexao sem responder" : "resposta invalida do servidor");
	size_t sp = l.find(' ');
	re.status = sp == std::string::npos ? 0 : atoi(l.c_str() + sp + 1);
	for (;;) {
		if (!line(l)) return fail("resposta incompleta do servidor");
		if (l.empty()) break;
		if (hd.size() > 65536) return fail("resposta invalida do servidor");
		hd += l + "\n";
	}
	if (re.status >= 301 && re.status <= 308 && re.status != 304) {
		next = headerOf(hd, "location");
		if (next.empty()) return fail("redirecionamento sem endereco");
		next = url_resolve(re.url, next);
		return false;
	}
	if (re.status != 200 && !rq.anyStatus) {
		const char* why = re.status == 404 ? " (nao encontrado)" : re.status == 403 ? " (acesso negado)"
		                : re.status == 429 ? " (pedidos demais: espere um pouco)" : re.status >= 500 ? " (servidor com problema)" : "";
		return fail("o servidor respondeu " + std::to_string(re.status) + why);
	}
	re.type = lowerStr(headerOf(hd, "content-type"));
	re.gzipped = lowerStr(headerOf(hd, "content-encoding")).find("gzip") != std::string::npos;
	if (re.gzipped && !rq.gzip) return fail("o servidor mandou o arquivo compactado sem ser pedido");
	bool chunked = lowerStr(headerOf(hd, "transfer-encoding")).find("chunked") != std::string::npos;
	std::string cl = headerOf(hd, "content-length");
	bool hasLen = !chunked && !cl.empty();
	if (hasLen) re.total = strtoull(cl.c_str(), nullptr, 10);
	if (rq.begin && !rq.begin(re.total)) return fail("cancelado");

	// entrega ate 'want' bytes ao destino
	auto body = [&](uint64_t want, bool untilEof) -> bool {
		while (want || untilEof) {
			if (!fill()) return untilEof && re.error.empty();
			size_t k = untilEof ? len - pos : size_t(std::min<uint64_t>(want, len - pos));
			if (!rq.sink(buf + pos, k)) return fail("erro de gravacao");
			pos += k;
			re.done += k;
			if (!untilEof) want -= k;
			if (rq.poll && !rq.poll(re.done, re.total)) { re.cancelled = true; return fail("cancelado"); }
		}
		return true;
	};
	if (chunked) {
		for (;;) {
			if (!line(l)) return fail("conexao interrompida");
			char* end = nullptr;
			uint64_t n = strtoull(l.c_str(), &end, 16);
			if (end == l.c_str()) return fail("resposta invalida do servidor");
			if (!n) return true;
			if (!body(n, false)) return fail("conexao interrompida");
			if (!line(l)) return fail("conexao interrompida");
		}
	}
	if (!body(re.total, !hasLen)) return fail("conexao interrompida");
	return true;
}

} // namespace

const std::string& http_stage() { return g_Stage; }

static bool g_LogOn = true;
void http_log_enable(bool on) { g_LogOn = on; }

void http_log(const std::string& line)
{
	if (!g_LogOn) { CLogger::Get()->Write("http", LogDebug, "%s", line.c_str()); return; } // so na serial
	char t[24];
	uint64_t ms = txt::nowMs();
	snprintf(t, sizeof t, "%7u.%03u ", unsigned(ms / 1000), unsigned(ms % 1000));
	std::string l = t + line + "\n";
	f_mkdir("/msxpi/user");
	FIL f;
	if (f_open(&f, "/msxpi/user/acervo.log", FA_WRITE | FA_OPEN_APPEND) != FR_OK) return;
	if (f_size(&f) > 65536) { f_lseek(&f, 0); f_truncate(&f); }
	UINT w = 0;
	f_write(&f, l.data(), UINT(l.size()), &w);
	f_close(&f);
	sdcache_flush(); // vale mesmo se a energia for cortada logo depois
}

void http_trust_host(const std::string& host) { g_Trusted.insert(host); }

bool http_get(const HttpRequest& request, HttpReply& re)
{
	HttpRequest rq = request;
	re = HttpReply();
	re.url = rq.url;
	int retries = 2;
	for (int i = 0; i <= kMaxRedirects; ++i) {
		std::string next;
		http_log("abrindo " + re.url.substr(0, re.url.find('?'))); // a consulta pode ter dados de login
		bool ok = one(rq, re, next);
		g_Stage.clear();
		http_log(ok ? "ok, " + std::to_string(re.done) + " bytes" : !next.empty() ? "redirecionado" : "ERRO: " + re.error);
		if (ok) return true;
		if (next.empty()) {
			// a conexao caiu antes de qualquer resposta: espera um pouco e repete
			if (re.status || re.cancelled || re.badCert || re.noRetry || !retries-- || !net_started()) return false;
			std::string same = re.url;
			for (uint64_t end = txt::nowMs() + 1500; txt::nowMs() < end;) {
				if (rq.poll && !rq.poll(0, 0)) { re.cancelled = true; re.error = "cancelado"; return false; }
				txt::idle();
			}
			re = HttpReply();
			re.url = same;
			--i;
			continue;
		}
		if (re.url.compare(0, 8, "https://") == 0 && next.compare(0, 8, "https://") != 0) {
			re.error = "o servidor mandou para um endereco sem HTTPS: " + next;
			return false;
		}
		if (re.status != 307 && re.status != 308) { rq.isPost = false; rq.post.clear(); } // formulario aceito: segue com GET
		std::string keep = next;
		re = HttpReply();
		re.url = keep;
	}
	re.error = "redirecionamentos demais";
	return false;
}

bool http_fetch(const std::string& url, std::string& out, HttpReply& re,
                const std::function<bool(uint64_t, uint64_t)>& poll, size_t maxSize)
{
	std::string raw;
	HttpRequest rq;
	rq.url = url;
	rq.gzip = true;
	rq.poll = poll;
	bool big = false;
	rq.sink = [&](const uint8_t* p, size_t n) {
		if (raw.size() + n > maxSize) { big = true; return false; }
		raw.append(reinterpret_cast<const char*>(p), n);
		return true;
	};
	if (!http_get(rq, re)) { if (big) re.error = "pagina grande demais"; return false; }
	if (!re.gzipped) { out = std::move(raw); return true; }
	out.clear();
	z_stream z{};
	if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK) { re.error = "falta memoria"; return false; }
	z.next_in = reinterpret_cast<Bytef*>(raw.data());
	z.avail_in = uInt(raw.size());
	std::string chunk(65536, '\0');
	int r;
	do {
		z.next_out = reinterpret_cast<Bytef*>(chunk.data());
		z.avail_out = uInt(chunk.size());
		r = inflate(&z, Z_NO_FLUSH);
		if (r != Z_OK && r != Z_STREAM_END) break;
		out.append(chunk, 0, chunk.size() - z.avail_out);
	} while (r != Z_STREAM_END);
	inflateEnd(&z);
	if (r != Z_STREAM_END) { re.error = "pagina compactada com erro"; return false; }
	return true;
}

// ---------------------------------------------------------------- enderecos
bool Url::Parse(const std::string& s)
{
	std::string low = lowerStr(s.substr(0, 8));
	size_t p;
	if (low == "https://") { https = true; p = 8; port = 443; }
	else if (low.compare(0, 7, "http://") == 0) { https = false; p = 7; port = 80; }
	else return false;
	size_t e = s.find_first_of("/?#", p);
	std::string auth = s.substr(p, e == std::string::npos ? std::string::npos : e - p);
	if (auth.empty() || auth.find_first_of("@ \t\r\n") != std::string::npos) return false;
	size_t c = auth.find(':');
	if (c != std::string::npos) {
		port = unsigned(atoi(auth.c_str() + c + 1));
		if (!port || port > 65535) return false;
		auth.erase(c);
	}
	host = lowerStr(auth);
	path = e == std::string::npos ? "/" : s.substr(e);
	if (path[0] != '/') path = "/" + path;
	size_t h = path.find('#');
	if (h != std::string::npos) path.erase(h);
	// espacos e acentos digitados a mao precisam ser codificados
	std::string enc;
	for (unsigned char ch : path) {
		if (ch <= 0x20 || ch >= 0x7F || ch == '"' || ch == '<' || ch == '>') { char b[4]; snprintf(b, sizeof b, "%%%02X", ch); enc += b; }
		else enc += char(ch);
	}
	path = enc;
	return !host.empty();
}

std::string Url::Str() const
{
	std::string s = (https ? "https://" : "http://") + host;
	if (port != (https ? 443u : 80u)) s += ":" + std::to_string(port);
	return s + path;
}

std::string url_resolve(const std::string& base, const std::string& ref)
{
	std::string low = lowerStr(ref.substr(0, 8));
	if (low.compare(0, 7, "http://") == 0 || low == "https://") return ref;
	Url b;
	if (!b.Parse(base)) return ref;
	if (ref.compare(0, 2, "//") == 0) return std::string(b.https ? "https:" : "http:") + ref;
	size_t q = b.path.find('?');
	if (q != std::string::npos) b.path.erase(q);
	std::string r = ref.substr(0, ref.find('#')), query;
	q = r.find('?');
	if (q != std::string::npos) { query = r.substr(q); r.erase(q); }
	std::string full = r.empty() ? b.path : r[0] == '/' ? r : b.path.substr(0, b.path.rfind('/') + 1) + r;
	// resolve "." e ".."
	std::string out;
	size_t i = 0;
	bool dir = false;
	while (i < full.size()) {
		size_t j = full.find('/', i + 1);
		std::string seg = full.substr(i + 1, j == std::string::npos ? std::string::npos : j - i - 1);
		dir = j == std::string::npos && (seg.empty() || seg == "." || seg == "..");
		if (seg == "..") { size_t k = out.rfind('/'); out.erase(k == std::string::npos ? 0 : k); }
		else if (!seg.empty() && seg != ".") out += "/" + seg;
		if (j == std::string::npos) break;
		i = j;
	}
	if (dir || out.empty()) out += "/";
	b.path = out + query;
	return b.Str();
}

std::string url_decode(const std::string& s)
{
	auto hx = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
	std::string o;
	for (size_t i = 0; i < s.size(); ++i) {
		if (s[i] == '%' && i + 2 < s.size() && hx(s[i + 1]) >= 0 && hx(s[i + 2]) >= 0) { o += char(hx(s[i + 1]) * 16 + hx(s[i + 2])); i += 2; }
		else o += s[i];
	}
	return o;
}

std::string url_encode_path(const std::string& s)
{
	std::string o;
	for (unsigned char c : s) {
		if (isalnum(c) || strchr("/-_.~()!*',", c)) o += char(c);
		else { char b[4]; snprintf(b, sizeof b, "%%%02X", c); o += b; }
	}
	return o;
}
