// MSXPi - cache de setores do cartao SD/pendrive (abaixo do FatFs)
//
// O openMSX le e grava imagens de disco/HD de 512 em 512 bytes, e o FatFs
// relê a FAT/diretorios a cada busca. Cada operacao pequena vira um comando
// ao cartao, que custa quase o mesmo que ler 16 KB. O cache le blocos de 16 KB
// de uma vez, guarda as gravacoes na RAM e as grava juntas (write-back) apos
// um instante sem gravacoes, em f_sync/f_close e antes de desligar.
#ifndef MSXPI_SDCACHE_H
#define MSXPI_SDCACHE_H

#ifdef __cplusplus
extern "C" {
#endif

// liga/desliga o cache (desligado: so conta as operacoes)
void sdcache_enable(int on);
int sdcache_enabled(void);
// grava tudo que estiver pendente (chamar antes de desligar/reiniciar)
void sdcache_flush(void);
// blocos ainda nao gravados (depois de um flush, > 0 = o cartao recusou a gravacao)
unsigned sdcache_pending(void);
// chamado no laco principal: grava as pendencias apos um tempo sem gravar
void sdcache_service(void);
// estatisticas em texto (comando "sdstats" do console); reset zera os contadores
void sdcache_stats(char* buf, unsigned size, int reset);
// instala os ganchos no diskio do FatFs
void sdcache_install(void);

#ifdef __cplusplus
}
#endif

#endif
