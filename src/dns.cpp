// MSXPi - resolucao de nomes (ver dns.h). O CDNSClient do Circle so usa um
// servidor e desiste se ele nao responder.
#include "dns.h"
#include "input.h"
#include "kernel.h"
#include "http.h"
#include "network.h"
#include "textscreen.h"

#include <circle/bcmrandom.h>
#include <circle/net/in.h>
#include <circle/net/netsubsystem.h>
#include <circle/net/socket.h>

#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

namespace {

struct Cached { u8 ip[4]; uint64_t until; };
std::map<std::string, Cached> g_Cache;
std::string g_Preferred;

bool parseIP4(const std::string& s, u8* ip)
{
	unsigned a, b, c, d; char x;
	if (sscanf(s.c_str(), "%u.%u.%u.%u%c", &a, &b, &c, &d, &x) != 4 || a > 255 || b > 255 || c > 255 || d > 255) return false;
	ip[0] = u8(a); ip[1] = u8(b); ip[2] = u8(c); ip[3] = u8(d);
	return true;
}

std::string ipStr(const u8* p)
{
	char b[20]; snprintf(b, sizeof b, "%u.%u.%u.%u", p[0], p[1], p[2], p[3]);
	return b;
}

enum Result { Found, NoName, NoReply, Refused, Cancelled };

// pula um nome (rotulos e/ou ponteiro de compressao)
bool skipName(const u8* m, size_t n, size_t& p)
{
	while (p < n) {
		u8 l = m[p];
		if ((l & 0xC0) == 0xC0) { p += 2; return p <= n; }
		if (l & 0xC0) return false;
		p += size_t(l) + 1;
		if (l == 0) return p <= n;
	}
	return false;
}

// Mine = falso: resposta de outra pergunta, ignorar
Result parseReply(const u8* m, size_t n, unsigned id, u8* ip, bool* mine)
{
	*mine = false;
	auto w = [&](size_t p) { return unsigned(m[p] << 8 | m[p + 1]); };
	if (n < 12 || w(0) != id || !(m[2] & 0x80)) return Refused;
	*mine = true;
	unsigned rcode = m[3] & 15;
	if (rcode == 3) return NoName;
	if (rcode != 0) return Refused;
	size_t p = 12;
	for (unsigned q = w(4); q; q--) {
		if (!skipName(m, n, p)) return Refused;
		p += 4;
	}
	for (unsigned a = w(6); a; a--) {
		if (!skipName(m, n, p) || p + 10 > n) return Refused;
		unsigned type = w(p), cls = w(p + 2), len = w(p + 8);
		p += 10;
		if (p + len > n) return Refused;
		if (type == 1 && cls == 1 && len == 4) { memcpy(ip, m + p, 4); return Found; }
		p += len; // CNAME etc.
	}
	return (m[2] & 2) ? Refused : NoName; // cortada, ou sem endereco IPv4
}

Result ask(CNetSubSystem* net, const u8* server, const std::string& host, u8* ip, const std::function<bool()>& poll)
{
	static CBcmRandomNumberGenerator rng;
	unsigned id = rng.GetNumber() & 0xFFFF;
	std::vector<u8> q = {u8(id >> 8), u8(id), 1, 0, 0, 1, 0, 0, 0, 0, 0, 0};
	size_t s = 0;
	while (s < host.size()) {
		size_t e = host.find('.', s);
		if (e == std::string::npos) e = host.size();
		if (e == s || e - s > 63) return NoName;
		q.push_back(u8(e - s));
		q.insert(q.end(), host.begin() + s, host.begin() + e);
		s = e + 1;
	}
	for (u8 c : {0, 0, 1, 0, 1}) q.push_back(c); // fim do nome, tipo A, classe IN
	if (host.empty() || q.size() > 300) return NoName;

	for (int attempt = 0; attempt < 2; attempt++) {
		CSocket sock(net, IPPROTO_UDP);
		CIPAddress to(server);
		if (sock.Connect(to, 53) != 0) return NoReply;
		if (sock.Send(q.data(), unsigned(q.size()), 0) != int(q.size())) return NoReply;
		uint64_t end = txt::nowMs() + 2000;
		while (txt::nowMs() < end) {
			u8 rx[FRAME_BUFFER_SIZE];
			int r = sock.Receive(rx, sizeof rx, MSG_DONTWAIT);
			if (r < 0) { net_sleep_us(200000); break; } // destino inacessivel
			if (r > 0) {
				bool mine;
				Result res = parseReply(rx, size_t(r), id, ip, &mine);
				if (mine) return res;
				continue;
			}
			if (poll && !poll()) return Cancelled;
			msxpi_platform_poll();
			net_sleep_us(1000);
		}
	}
	return NoReply;
}

} // namespace

void dns_set_preferred(const std::string& ip) { g_Preferred = ip; }
void dns_forget(const std::string& host) { g_Cache.erase(host); }

bool dns_resolve(const std::string& name, CIPAddress* out, std::string* err, const std::function<bool()>& poll)
{
	std::string host = name;
	if (!host.empty() && host.back() == '.') host.pop_back();
	u8 ip[4];
	if (parseIP4(host, ip)) { out->Set(ip); return true; }
	auto c = g_Cache.find(host);
	if (c != g_Cache.end() && c->second.until > txt::nowMs()) { out->Set(c->second.ip); return true; }

	CNetSubSystem* net = CNetSubSystem::Get();
	std::vector<std::string> servers;
	auto add = [&](const std::string& s) {
		u8 t[4];
		if (!parseIP4(s, t) || (t[0] | t[1] | t[2] | t[3]) == 0) return;
		for (auto& o : servers) if (o == s) return;
		servers.push_back(s);
	};
	add(g_Preferred);
	add(ipStr(net->GetConfig()->GetDNSServer()->Get()));
	add(ipStr(net->GetConfig()->GetDefaultGateway()->Get()));
	add("1.1.1.1");
	add("8.8.8.8");

	std::string tried;
	for (auto& s : servers) {
		u8 srv[4];
		parseIP4(s, srv);
		Result r = ask(net, srv, host, ip, poll);
		const char* why = r == Found ? "ok" : r == NoName ? "nome nao existe" : r == NoReply ? "sem resposta" : r == Refused ? "recusou" : "cancelado";
		http_log("  DNS " + s + ": " + (r == Found ? ipStr(ip) : std::string(why)));
		if (r == Cancelled) { *err = "cancelado"; return false; }
		if (r == NoName) { *err = "o endereco " + host + " nao existe (DNS " + s + ")"; return false; }
		if (r == Found) {
			if (ip[0] == 0 || ip[0] == 127) { *err = host + " esta bloqueado pelo DNS " + s; return false; }
			if (g_Cache.size() > 50) g_Cache.clear();
			g_Cache[host] = {{ip[0], ip[1], ip[2], ip[3]}, txt::nowMs() + 600000};
			out->Set(ip);
			return true;
		}
		tried += (tried.empty() ? "" : ", ") + s;
	}
	*err = "nenhum DNS respondeu (" + tried + ")";
	return false;
}
