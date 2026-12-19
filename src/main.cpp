// MSXPi - ponto de entrada (Circle chama main() apos o boot)
#include "kernel.h"
#include "sdcache.h"
#include <circle/startup.h>

int main(void)
{
	// o objeto nao e destruido: alguns destrutores do Circle nao existem
	static CKernel Kernel;
	if (!Kernel.Initialize()) {
		// sem tela: o LED verde pisca N vezes (N = etapa que falhou)
		Kernel.BlinkForever(Kernel.FailStage() ? Kernel.FailStage() : 9);
		halt();
		return EXIT_HALT;
	}
	CKernel::TShutdownMode mode = Kernel.Run();
	sdcache_flush(); // grava o que estiver pendente no cartao
	if (mode == CKernel::ShutdownReboot) {
		reboot();
		return EXIT_REBOOT;
	}
	halt();
	return EXIT_HALT;
}
