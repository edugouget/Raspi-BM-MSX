// MSXPi - cliente HTTP/HTTPS (GET) sobre a pilha TCP/IP da Circle e o mbedTLS.
// Uma conexao por vez; a espera atende teclado e tarefas de rede pelo 'poll'.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

struct HttpRequest {
	std::string url;
	bool isPost = false;    // envia 'post' (formulario)
	std::string post;
	bool anyStatus = false; // entrega o corpo mesmo com status diferente de 200
	bool quick = false;     // uma tentativa curta de conexao
	bool gzip = false;      // aceita resposta compactada (so com http_fetch)
	// chamado durante as esperas e a cada bloco; false = cancelar.
	// total = 0 se o servidor nao informou o tamanho
	std::function<bool(uint64_t done, uint64_t total)> poll;
	// inicio do corpo (so com status 200); false = desistir
	std::function<bool(uint64_t total)> begin;
	std::function<bool(const uint8_t* p, size_t n)> sink;
};

struct HttpReply {
	int status = 0;
	std::string url;        // endereco final (depois dos redirecionamentos)
	std::string type;
	std::string error;      // "" se deu certo
	bool cancelled = false;
	bool badCert = false;   // certificado nao reconhecido (ver http_trust_host)
	bool noRetry = false;     // nome nao resolvido ou servidor mudo (nao adianta repetir)
	std::string certHost;
	bool gzipped = false;
	uint64_t total = 0, done = 0;
};

// true = status 200 e corpo completo
bool http_get(const HttpRequest& rq, HttpReply& re);
// Baixa para a memoria (paginas e indices), descompactando se preciso
bool http_fetch(const std::string& url, std::string& body, HttpReply& re,
                const std::function<bool(uint64_t, uint64_t)>& poll, size_t maxSize = 32u << 20);
// aceita o certificado deste servidor sem verificar, ate desligar
// Etapa atual ("procurando o endereco", "conectando"...), para mostrar na tela
const std::string& http_stage();
// Registro das etapas em /msxpi/user/acervo.log (reinicia quando passa de 64 KB)
void http_log(const std::string& line);
void http_log_enable(bool on); // desliga enquanto o TIC-80 usa a rede
void http_trust_host(const std::string& host);

// ---- enderecos
struct Url {
	bool https = true;
	std::string host;
	unsigned port = 443;
	std::string path = "/"; // ja codificado, com a consulta (?...)
	bool Parse(const std::string& s);
	std::string Str() const;
};
std::string url_resolve(const std::string& base, const std::string& ref);
std::string url_decode(const std::string& s);
std::string url_encode_path(const std::string& utf8); // mantem as barras
