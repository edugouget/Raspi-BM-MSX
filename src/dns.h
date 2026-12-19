// MSXPi - resolucao de nomes (DNS) com varios servidores
#pragma once
#include <circle/net/ipaddress.h>
#include <functional>
#include <string>

// Tenta, em ordem: dns= do msxpi.ini, o servidor do DHCP, o roteador e os
// publicos 1.1.1.1 e 8.8.8.8. So passa ao proximo se um nao responder ou
// recusar; "nome nao existe" e resposta final. poll() falso cancela.
bool dns_resolve(const std::string& host, CIPAddress* ip, std::string* err, const std::function<bool()>& poll = {});
void dns_forget(const std::string& host); // tira da memoria (o servidor nao atendeu)
void dns_set_preferred(const std::string& ip); // dns= do msxpi.ini
