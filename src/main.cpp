// MSXPi - ponto de entrada (Circle chama main() apos o boot)
#include "kernel.h"
#include "sdcache.h"
#include <circle/startup.h>
#include <circle/timer.h>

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
	Kernel.StopWatchdog(); // nao deve escrever por cima do aviso
	Kernel.StatusText(mode == CKernel::ShutdownReboot ? "Restarting..." : "Powering off...", "Saving data to the card. Do not turn off the power yet.");
	sdcache_flush(); // grava o que estiver pendente no cartao
	if (sdcache_pending()) sdcache_flush(); // segunda tentativa
	if (mode == CKernel::ShutdownReboot) {
		reboot();
		return EXIT_REBOOT;
	}
	CTimer::SimpleMsDelay(500); // o cartao termina o trabalho interno dele
	Kernel.ShowPowerOff(sdcache_pending() != 0);
	halt(); // a imagem continua na tela
	return EXIT_HALT;
}
