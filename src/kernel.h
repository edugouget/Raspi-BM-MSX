// MSXPi - kernel Circle (Raspberry Pi 3B+, AArch64, bare-metal)
#pragma once

#include <circle/actled.h>
#include <circle/bcmframebuffer.h>
#include <circle/devicenameservice.h>
#include <circle/exceptionhandler.h>
#include <circle/input/console.h>
#include <circle/interrupt.h>
#include <circle/koptions.h>
#include <circle/logger.h>
#include <circle/nulldevice.h>
#include <circle/serial.h>
#include <circle/sound/soundbasedevice.h>
#include <circle/timer.h>
#include <circle/types.h>
#include <circle/usb/usbhcidevice.h>
#include <fatfs/ff.h>
#include <SDCard/emmc.h>

#include "config.h"

// nome na tela inicial (duas linhas)
#define MSXPI_TITLE "MSX Emulator\nRaspberry Pi"

class CKernel
{
public:
	enum TShutdownMode { ShutdownNone, ShutdownHalt, ShutdownReboot };

	CKernel();
	~CKernel() = default;

	bool Initialize();
	TShutdownMode Run();

	static CKernel* Get() { return s_pThis; }

	// Etapa em que Initialize() parou (para o codigo de piscadas do LED)
	unsigned FailStage() const { return m_nStage; }
	void BlinkForever(unsigned n);

	// ---- servicos usados por platform.cpp / menu.cpp
	CBcmFrameBuffer* FrameBuffer() { return m_pFrameBuffer; }
	CTimer& Timer() { return m_Timer; }
	CSoundBaseDevice* Sound() { return m_pSound; }
	CSoundBaseDevice* Sound2() { return m_pSound2; } // P2 quando audio=both (o HDMI e o principal)
	unsigned SoundRate() const { return m_nSoundRate; }
	const char* SoundOutputs() const { return m_SoundOutputs; }
	bool OpenSound(unsigned nRate);
	void CloseSound();
	void PollDevices();          // plug-and-play USB (teclado, mouse, pendrive)
	// true quando a pasta /msxpi foi encontrada (cartao SD ou pendrive)
	bool StorageMounted() const { return m_bDataMounted; }
	// Descricao do problema com o armazenamento ("" se tudo certo)
	const char* StorageProblem() const { return m_StorageProblem; }
	MSXPiConfig& Config() { return m_Config; }

	// Mensagens de inicializacao/erro desenhadas direto na tela (sem LVGL).
	void StatusText(const char* pLine1, const char* pLine2 = nullptr);
	// Aviso final (tela limpa): pode cortar a energia, ou reiniciando
	void ShowPowerOff(bool unsaved);

	// Diagnostico da inicializacao: mostra no rodape o passo atual e ha quantos
	// segundos ele esta rodando (atualizado pelo timer, mesmo se o passo travar).
	void BootStep(const char* pStep);
	void BootStepsDone();
	// Vigia da emulacao: avisa no rodape se nenhum quadro sair por 2 s
	void StartWatchdog();
	void StopWatchdog();
	void BootDetail(const char* pText); // 2a linha do rodape (ex.: setor sendo lido)
	void StorageSelfTest();             // abre o msxpi.ini em camadas, com diagnostico
	void TraceStorage(bool on);         // mostra no rodape cada setor lido/gravado

private:
	bool MountStorage(unsigned nTimeoutMs);
	void DrawTextLine(const char* s, unsigned y, uint16_t color, bool clearRow);
	static void PanicHandler();
	static void BootStepTimer(TKernelTimerHandle hTimer, void* pParam, void* pContext);
	static void KeyStatusHandlerRaw(unsigned char ucModifiers, const unsigned char RawKeys[6]);
	static void MouseStatusHandler(unsigned nButtons, int nDX, int nDY, int nWheel);
	static void KeyboardRemoved(CDevice* pDevice, void* pContext);
	static void MouseRemoved(CDevice* pDevice, void* pContext);

private:
	CActLED            m_ActLED;
	CKernelOptions     m_Options;
	CDeviceNameService m_DeviceNameService;
	CNullDevice        m_NullDevice;
	CExceptionHandler  m_ExceptionHandler;
	CInterruptSystem   m_Interrupt;
	CSerialDevice      m_Serial;
	CTimer             m_Timer;
	CLogger            m_Logger;
	CUSBHCIDevice      m_USBHCI;
	CEMMCDevice        m_EMMC;
	CConsole           m_Console;   // stdin vazio, stdout/stderr -> serial

	CBcmFrameBuffer*   m_pFrameBuffer = nullptr;
	CSoundBaseDevice*  m_pSound = nullptr;
	CSoundBaseDevice*  m_pSound2 = nullptr;
	unsigned           m_nSoundRate = 0;
	const char*        m_SoundOutputs = "nenhuma";
	CDevice* volatile  m_pKeyboard = nullptr;
	CDevice* volatile  m_pMouse = nullptr;
	FATFS              m_USBFileSystem;
	FATFS              m_SDFileSystem;
	bool               m_bUSBMounted = false;
	bool               m_bDataMounted = false;
	bool               m_bSDMounted = false;
	char               m_StorageProblem[160] = "";
	unsigned           m_nLastPoll = 0;
	unsigned           m_nStage = 0;
	const char* volatile m_pBootStep = nullptr;
	volatile unsigned  m_nBootStepStart = 0;
	volatile bool      m_bBootTimer = false;
	volatile bool      m_bWatchdog = false;
	char               m_BootDetail[80] = "";
	MSXPiConfig        m_Config;

	static CKernel*    s_pThis;
};
