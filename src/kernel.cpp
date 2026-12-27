// MSXPi - kernel Circle: inicializa o hardware e entrega o controle ao emulador
#include "kernel.h"
#include "launcher.h"
#include "ticport.h"
#include <circle/bcmpropertytags.h>
#include "overlay.h"
#include "sdcache.h"
#include "network.h"
#include "input.h"
#include "emulator.h"

#include <circle/usb/usbkeyboard.h>
#include <circle/input/mouse.h>
#include <circle/sound/pwmsoundbasedevice.h>
#include <circle/sound/hdmisoundbasedevice.h>
#include <circle/string.h>
#include <circle_glue.h>
#include <cstring>
#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <cstdlib>
#include <malloc.h>

static const char FromKernel[] = "msxpi";

CKernel* CKernel::s_pThis = nullptr;

CKernel::CKernel()
	: m_Timer(&m_Interrupt)
	, m_Logger(m_Options.GetLogLevel(), &m_Timer)
	, m_USBHCI(&m_Interrupt, &m_Timer, TRUE) // TRUE = plug-and-play
	, m_EMMC(&m_Interrupt, &m_Timer, &m_ActLED)
	, m_Console(&m_NullDevice, &m_Serial)
{
	s_pThis = this;
	m_ActLED.Blink(3);
}

extern "C" void (*fatfs_disk_read_hook)(unsigned char, unsigned long long, unsigned, int);
static void DiskReadHook(unsigned char pdrv, unsigned long long sector, unsigned count, int phase);
static void StorageHook(unsigned char pdrv, unsigned long long sector, unsigned count, int phase);

bool CKernel::Initialize()
{
	m_nStage = 1; // interrupcoes / serial
	if (!m_Interrupt.Initialize()) return false;
	if (!m_Serial.Initialize(115200)) return false;

	// log: dispositivo dado em cmdline.txt (logdev=...), senao serial (GPIO 14/15)
	CDevice* pTarget = m_DeviceNameService.GetDevice(m_Options.GetLogDevice(), FALSE);
	if (!pTarget) pTarget = &m_Serial;
	m_nStage = 2; // logger / timer
	if (!m_Logger.Initialize(pTarget)) return false;
	m_Logger.RegisterPanicHandler(PanicHandler);
	if (!m_Timer.Initialize()) return false;
	m_nStage = 3; // framebuffer

	// Tela 16 bpp (RGB565). A largura acompanha a proporcao do modo HDMI, para a
	// GPU nao deixar faixas pretas: a imagem do MSX usa 480 (ou 640) colunas e o
	// painel lateral, o resto.
	// Pode ser fixada em cmdline.txt (width=/height=).
	unsigned dw = 0, dh = 0;
	{
		CBcmPropertyTags tags;
		TPropertyTagDisplayDimensions dim;
		if (tags.GetTag(PROPTAG_GET_DISPLAY_DIMENSIONS, &dim, sizeof dim)) { dw = dim.nWidth; dh = dim.nHeight; }
	}
	// Telas com 480 linhas ou mais: framebuffer de 480 linhas, imagem do MSX em
	// 640x480 sem reducao (modos de 512 colunas nitidos). Menores: 320 linhas.
	unsigned h = (dh >= 480) ? 480 : 320;
	unsigned iw = h == 480 ? 640 : 480;
	unsigned w = iw;
	if (dw >= 320 && dh >= 200 && dw * 3 > dh * 4 && dw * h > dh * iw) {
		w = (h * dw + dh / 2) / dh;
		w = (w + 8) & ~15u; // multiplo de 16 (alinhamento do framebuffer)
		if (w > iw + 256) w = iw + 256;
	}
	if (m_Options.GetWidth())  w = m_Options.GetWidth();
	if (m_Options.GetHeight()) h = m_Options.GetHeight();
	m_pFrameBuffer = new CBcmFrameBuffer(w, h, 16);
	if (!m_pFrameBuffer->Initialize()) {
		// tenta o tamanho que o firmware escolheu para a tela
		m_Logger.Write(FromKernel, LogWarning, "Framebuffer %ux%u indisponivel, usando o da tela", w, h);
		delete m_pFrameBuffer;
		m_pFrameBuffer = new CBcmFrameBuffer(0, 0, 16);
		if (!m_pFrameBuffer->Initialize()) {
			m_Logger.Write(FromKernel, LogError, "Framebuffer indisponivel");
			return false;
		}
	}
	m_Logger.Write(FromKernel, LogNotice, "Tela %ux%u pitch %u (modo HDMI %ux%u)", m_pFrameBuffer->GetWidth(), m_pFrameBuffer->GetHeight(), m_pFrameBuffer->GetPitch(), dw, dh);
	memset(reinterpret_cast<void*>(uintptr_t(m_pFrameBuffer->GetBuffer())), 0, m_pFrameBuffer->GetSize());
	StatusText(MSXPI_TITLE, "Starting USB...");

	// stdio do newlib: stdout/stderr do openMSX vao para a serial
	if (m_Console.Initialize()) CGlueStdioInit(m_Console);

	BootStep("SD card");
	if (m_EMMC.Initialize()) {
		m_bSDMounted = f_mount(&m_SDFileSystem, "SD:", 1) == FR_OK;
	}

	m_nStage = 4; // USB
	BootStep("starting USB controller");
	if (!m_USBHCI.Initialize()) {
		m_Logger.Write(FromKernel, LogError, "USB indisponivel");
		return false;
	}

	// Os arquivos do emulador ficam em /msxpi: primeiro no cartao SD; so se ele
	// nao tiver essa pasta e que o pendrive USB e procurado.
	FILINFO fiRoot;
	if (m_bSDMounted && f_stat("SD:" MSXPI_ROOT, &fiRoot) == FR_OK && (fiRoot.fattrib & AM_DIR)) {
		m_Logger.Write(FromKernel, LogNotice, "Usando " MSXPI_ROOT " do cartao SD");
		f_chdrive("SD:");
		m_bDataMounted = true;
	} else {
		StatusText(MSXPI_TITLE, "Looking for a USB drive (exFAT/FAT)...");
		m_bUSBMounted = MountStorage(6000);
		if (m_bUSBMounted) {
			f_chdrive("USB:");
			m_bDataMounted = true;
		} else {
			if (!m_StorageProblem[0])
				snprintf(m_StorageProblem, sizeof(m_StorageProblem), "Nenhum pendrive USB encontrado.");
			if (m_bSDMounted) f_chdrive("SD:");
		}
	}
	BootStep("selecting the /msxpi folder");
	f_chdir("/");
	m_nStage = 0;

	// configuracao e variaveis de ambiente usadas pelo openMSX
	// Diagnostico (lento): descomente para ver na tela cada setor lido e testar a leitura do msxpi.ini
	fatfs_disk_read_hook = StorageHook;
	sdcache_install();
	// StorageSelfTest();
	(void)DiskReadHook;
	BootStep("reading /msxpi/msxpi.ini");
	m_Config.Load(MSXPI_INI);
	setenv("HOME", MSXPI_USER, 1);
	setenv("OPENMSX_HOME", MSXPI_USER, 1);
	setenv("OPENMSX_SYSTEM_DATA", MSXPI_SHARE, 1);
	setenv("OPENMSX_USER_DATA", MSXPI_USER "/share", 1);
	BootStep("creating the user folder");
	f_mkdir(MSXPI_USER);
	f_mkdir(MSXPI_USER "/share");

	overlay_set_side(overlay_side_from_name(m_Config.overlay.c_str()));
	sdcache_enable(m_Config.sdcache != "off");
	msxpi_input_configure(m_Config.keyboard == "us" ? 0 : 1,
	                      msxpi_scancode_from_name(m_Config.menuKey.c_str()));
	BootStep("looking for keyboard/mouse");
	m_nLastPoll = 0;
	PollDevices();
	if (!m_pKeyboard) m_Logger.Write(FromKernel, LogWarning, "Nenhum teclado USB encontrado ainda");
	if (m_bDataMounted && m_Config.network != "off" && !m_Config.network.empty()) {
		BootStep(m_Config.network == "wifi" ? "starting Wi-Fi" : "starting the network");
		std::string err;
		if (!net_start(m_Config, &err) || !err.empty())
			m_Logger.Write(FromKernel, LogWarning, "rede: %s", err.c_str());
	}
	return true;
}

static void DiskReadHook(unsigned char pdrv, unsigned long long sector, unsigned count, int phase)
{
	static const char* const vol[] = {"SD", "SD2", "USB", "USB2", "USB3", "FD", "NVME"};
	char buf[80];
	snprintf(buf, sizeof buf, "%s setor %llu x%u %s", pdrv < 7 ? vol[pdrv] : "?", sector, count,
	         phase == 0 ? "lendo..." : phase == 1 ? "lido" : phase == 3 ? "gravando" : "ERRO");
	CKernel::Get()->BootDetail(buf);
	if (phase != 1) CLogger::Get()->Write("disk", LogDebug, "%s", buf);
}

static bool s_TraceStorage = false;

static void StorageHook(unsigned char pdrv, unsigned long long sector, unsigned count, int phase)
{
	if (s_TraceStorage) DiskReadHook(pdrv, sector, count, phase);
}

void CKernel::TraceStorage(bool on)
{
	s_TraceStorage = on;
	fatfs_disk_read_hook = StorageHook;
	if (!on) m_BootDetail[0] = 0;
}

void CKernel::StorageSelfTest()
{
	char buf[80];
	FILINFO fi;
	BootStep("teste: f_stat msxpi.ini");
	FRESULT r = f_stat(MSXPI_INI, &fi);
	snprintf(buf, sizeof buf, "f_stat=%d tam=%llu", int(r), (unsigned long long)fi.fsize);
	BootDetail(buf); m_Logger.Write(FromKernel, LogNotice, "%s", buf);
	if (r != FR_OK) return;

	static FIL f;
	BootStep("teste: f_open msxpi.ini (FatFs)");
	r = f_open(&f, MSXPI_INI, FA_READ);
	snprintf(buf, sizeof buf, "f_open=%d", int(r));
	BootDetail(buf); m_Logger.Write(FromKernel, LogNotice, "%s", buf);
	if (r != FR_OK) return;
	BootStep("teste: f_read msxpi.ini (FatFs)");
	static char data[256]; UINT n = 0;
	r = f_read(&f, data, sizeof data - 1, &n);
	snprintf(buf, sizeof buf, "f_read=%d bytes=%u", int(r), n);
	BootDetail(buf); m_Logger.Write(FromKernel, LogNotice, "%s", buf);
	f_close(&f);

	{
		BootStep("teste: open() (cola Circle)");
		int fd = open(MSXPI_INI, O_RDONLY);
		snprintf(buf, sizeof buf, "open=%d", fd); BootDetail(buf);
		if (fd < 0) return;
		BootStep("teste: stat() direto");
		{ struct stat st0{}; int r0 = stat(MSXPI_INI, &st0);
		  snprintf(buf, sizeof buf, "stat=%d tam=%ld", r0, long(st0.st_size)); BootDetail(buf); }
		BootStep("teste: f_sync (FatFs)");
		{ static FIL f2; FRESULT r2 = f_open(&f2, MSXPI_INI, FA_READ);
		  FRESULT r3 = r2 == FR_OK ? f_sync(&f2) : r2;
		  if (r2 == FR_OK) f_close(&f2);
		  snprintf(buf, sizeof buf, "f_open=%d f_sync=%d", int(r2), int(r3)); BootDetail(buf); }
		BootStep("teste: fstat()");
		struct stat st{};
		int rs = fstat(fd, &st);
		snprintf(buf, sizeof buf, "fstat=%d tam=%ld blk=%ld", rs, long(st.st_size), long(st.st_blksize)); BootDetail(buf);
		BootStep("teste: read()");
		char tmp[64];
		int rr = int(read(fd, tmp, sizeof tmp));
		snprintf(buf, sizeof buf, "read=%d", rr); BootDetail(buf);
		BootStep("teste: close()");
		close(fd);
		BootStep("teste: stat()");
		rs = stat(MSXPI_INI, &st);
		snprintf(buf, sizeof buf, "stat=%d", rs); BootDetail(buf);
		BootStep("teste: malloc(1024)");
		void* pm = malloc(1024);
		snprintf(buf, sizeof buf, "malloc=%p", pm); BootDetail(buf);
		free(pm);
		BootStep("teste: escrever em stderr");
		fputs("msxpi: teste stderr\n", stderr);
		BootStep("teste: escrever em stdout");
		fputs("msxpi: teste stdout\n", stdout);
		fflush(stdout);
		BootDetail("stdout/stderr ok");
	}
	BootStep("teste: fopen msxpi.ini (newlib)");
	FILE* fp = fopen(MSXPI_INI, "r");
	snprintf(buf, sizeof buf, "fopen=%s", fp ? "ok" : "falhou");
	BootDetail(buf); m_Logger.Write(FromKernel, LogNotice, "%s", buf);
	if (!fp) return;
	BootStep("teste: fgets msxpi.ini (newlib)");
	char line[128];
	bool ok = fgets(line, sizeof line, fp) != nullptr;
	BootStep("teste: fclose (newlib)");
	fclose(fp);
	BootDetail(ok ? "fgets ok" : "fgets vazio");
}

bool CKernel::MountStorage(unsigned nTimeoutMs)
{
	unsigned start = m_Timer.GetClockTicks();
	while (true) {
		BootStep("waiting for a USB drive");
		m_USBHCI.UpdatePlugAndPlay();
		if (m_DeviceNameService.GetDevice("umsd1", TRUE)) {
			BootStep("mounting the USB drive");
			FRESULT r = f_mount(&m_USBFileSystem, "USB:", 1);
			if (r == FR_OK) {
				m_Logger.Write(FromKernel, LogNotice, "Pendrive montado");
				return true;
			}
			snprintf(m_StorageProblem, sizeof(m_StorageProblem),
			         "Pendrive encontrado, mas nao foi possivel monta-lo (FatFs %d). "
			         "Use exFAT ou FAT32.", int(r));
			m_Logger.Write(FromKernel, LogError, "%s", m_StorageProblem);
			return false;
		}
		if (m_Timer.GetClockTicks() - start > nTimeoutMs * (CLOCKHZ / 1000)) return false;
		m_Timer.MsDelay(50);
	}
}

void CKernel::PollDevices()
{
	unsigned now = m_Timer.GetClockTicks();
	if (m_nLastPoll && now - m_nLastPoll < CLOCKHZ / 10) return; // no maximo 10x por segundo
	m_nLastPoll = now;

	// UpdatePlugAndPlay() so devolve TRUE quando o barramento mudou; o teclado
	// pode ter sido enumerado antes (na espera do pendrive), entao procuramos
	// os dispositivos sempre, nao so quando houve mudanca.
	m_USBHCI.UpdatePlugAndPlay();

	if (!m_pKeyboard) {
		if (auto* kbd = static_cast<CUSBKeyboardDevice*>(m_DeviceNameService.GetDevice("ukbd1", FALSE))) {
			kbd->RegisterKeyStatusHandlerRaw(KeyStatusHandlerRaw);
			kbd->RegisterRemovedHandler(KeyboardRemoved, this);
			m_pKeyboard = kbd;
			m_Logger.Write(FromKernel, LogNotice, "Teclado conectado");
		}
	}
	if (!m_pMouse) {
		if (auto* mouse = static_cast<CMouseDevice*>(m_DeviceNameService.GetDevice("mouse1", FALSE))) {
			mouse->RegisterStatusHandler(MouseStatusHandler);
			mouse->RegisterRemovedHandler(MouseRemoved, this);
			m_pMouse = mouse;
			m_Logger.Write(FromKernel, LogNotice, "Mouse conectado");
		}
	}
}

void CKernel::KeyboardRemoved(CDevice*, void* pContext)
{
	static_cast<CKernel*>(pContext)->m_pKeyboard = nullptr;
	msxpi_input_flush();
}

void CKernel::MouseRemoved(CDevice*, void* pContext)
{
	static_cast<CKernel*>(pContext)->m_pMouse = nullptr;
}

// Chamado em contexto de interrupcao a cada relatorio HID do teclado.
void CKernel::KeyStatusHandlerRaw(unsigned char ucModifiers, const unsigned char RawKeys[6])
{
	static unsigned char lastMods = 0;
	static unsigned char lastKeys[6] = {};

	// modificadores: bit n -> scancode 0xE0 + n (LCtrl LShift LAlt LGUI RCtrl RShift RAlt RGUI)
	unsigned char changed = ucModifiers ^ lastMods;
	for (int i = 0; i < 8; ++i) {
		if (changed & (1 << i)) {
			msxpi_input_event ev{};
			ev.type = MSXPI_IN_KEY;
			ev.scancode = 0xE0 + i;
			ev.down = (ucModifiers >> i) & 1;
			msxpi_input_push(ev);
		}
	}
	lastMods = ucModifiers;

	// 0x01 = ErrorRollOver (teclas demais): ignora o relatorio
	for (int i = 0; i < 6; ++i) if (RawKeys[i] == 0x01) return;

	auto contains = [](const unsigned char* keys, unsigned char k) {
		for (int i = 0; i < 6; ++i) if (keys[i] == k) return true;
		return false;
	};
	for (int i = 0; i < 6; ++i) { // soltas
		unsigned char k = lastKeys[i];
		if (k > 3 && !contains(RawKeys, k)) {
			msxpi_input_event ev{}; ev.type = MSXPI_IN_KEY; ev.scancode = k; ev.down = 0;
			msxpi_input_push(ev);
		}
	}
	for (int i = 0; i < 6; ++i) { // pressionadas
		unsigned char k = RawKeys[i];
		if (k > 3 && !contains(lastKeys, k)) {
			msxpi_input_event ev{}; ev.type = MSXPI_IN_KEY; ev.scancode = k; ev.down = 1;
			msxpi_input_push(ev);
		}
	}
	memcpy(lastKeys, RawKeys, 6);
}

void CKernel::MouseStatusHandler(unsigned nButtons, int nDX, int nDY, int nWheel)
{
	msxpi_input_event ev{};
	ev.type = MSXPI_IN_MOUSE;
	ev.dx = nDX; ev.dy = nDY;
	ev.buttons = int(nButtons); // MOUSE_BUTTON_LEFT=1, RIGHT=2, MIDDLE=4
	ev.wheel = nWheel;
	msxpi_input_push(ev);
}

// Abre um dispositivo de som (fila de 300 ms: o openMSX mantem ~100 ms + um
// fragmento enfileirado). nullptr se nao iniciar (ex.: monitor DVI sem som).
static CSoundBaseDevice* openDevice(CSoundBaseDevice* d)
{
	if (!d->AllocateQueue(300)) { delete d; return nullptr; }
	d->SetWriteFormat(SoundFormatFloat32, 2);
	if (!d->Start()) { delete d; return nullptr; }
	return d;
}

bool CKernel::OpenSound(unsigned nRate)
{
	(void)nRate; // a frequencia e fixada pelo dispositivo
	if (m_pSound) return true;
	const std::string& a = m_Config.audio;
	bool hdmi = a == "hdmi" || a == "both" || a == "ambos";
	bool pwm = a == "pwm" || a == "both" || a == "ambos" || !hdmi;
	if (hdmi) {
		// 48 kHz (o HDMI so aceita 32/44,1/48 kHz); com "both" o P2 usa a mesma taxa
		m_pSound = openDevice(new CHDMISoundBaseDevice(&m_Interrupt, 48000, 384 * 10));
		if (m_pSound) m_nSoundRate = 48000;
		else CLogger::Get()->Write("msxpi", LogWarning, "som pelo HDMI nao iniciou: usando so o P2");
	}
	if (pwm) {
		unsigned rate = m_pSound ? 48000 : 44100;
		CSoundBaseDevice* p = openDevice(new CPWMSoundBaseDevice(&m_Interrupt, rate, 2048));
		if (!p) CLogger::Get()->Write("msxpi", LogWarning, "som pelo P2 (PWM) nao iniciou");
		else if (m_pSound) m_pSound2 = p;
		else { m_pSound = p; m_nSoundRate = rate; }
	}
	m_SoundOutputs = !m_pSound ? "nenhuma" : m_pSound2 ? "HDMI + P2" : m_nSoundRate == 48000 ? "HDMI" : "P2 (analogico)";
	return m_pSound != nullptr;
}

void CKernel::CloseSound()
{
	for (CSoundBaseDevice** pp : {&m_pSound2, &m_pSound}) {
		if (!*pp) continue;
		(*pp)->Cancel();
		while ((*pp)->IsActive()) m_Timer.MsDelay(1);
		delete *pp;
		*pp = nullptr;
	}
	m_SoundOutputs = "nenhuma";
}

// A pilha do Circle (128 KB) e pequena para o openMSX (parser XML recursivo,
// buffers de linha nos renderizadores): o emulador roda numa pilha de 8 MB.
static bool s_EmuResult = false;
static void EmulatorTrampoline()
{
	CKernel* k = CKernel::Get();
	const std::string& start = k->Config().emulator;
	if (k->StorageMounted() && start != "openmsx") { // sem cartao o openMSX mostra o aviso
		Launch what = start == "tic80" ? Launch::Tic80 : Launch::PowerOff;
		if (start != "tic80") { k->BootStepsDone(); what = RunLauncher(0); }
		while (what == Launch::Tic80) {
			k->StatusText(MSXPI_TITLE, "Starting TIC-80");
			RunTic80();
			what = RunLauncher(1);
		}
		if (what == Launch::PowerOff) { s_EmuResult = false; return; }
	}
	s_EmuResult = EmulatorMain();
}

static void RunOnStack(void (*fn)(), void* stackTop)
{
	asm volatile(
		"mov x19, sp\n\t"
		"mov sp, %0\n\t"
		"blr %1\n\t"
		"mov sp, x19\n\t"
		:
		: "r"(stackTop), "r"(fn)
		: "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11",
		  "x12", "x13", "x14", "x15", "x16", "x17", "x18", "x19", "x30",
		  "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v16", "v17", "v18", "v19",
		  "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31",
		  "cc", "memory");
}

void CKernel::BlinkForever(unsigned n)
{
	// codigo de erro: n piscadas, pausa de 2 s, repete
	while (true) {
		m_ActLED.Blink(n, 250, 250);
		CTimer::SimpleMsDelay(2000);
	}
}

CKernel::TShutdownMode CKernel::Run()
{
	m_Logger.Write(FromKernel, LogNotice, "MSXPi iniciado (" __DATE__ " " __TIME__ ")");
	constexpr size_t STACK = 8u << 20;
	void* stack = memalign(64, STACK);
	if (!stack) return EmulatorMain() ? ShutdownReboot : ShutdownHalt;
	RunOnStack(EmulatorTrampoline, static_cast<char*>(stack) + STACK);
	return s_EmuResult ? ShutdownReboot : ShutdownHalt;
}


// A newlib, ao falhar um assert() (ou em abort()/exit()), chama _exit(), que no
// Circle so faz halt() com as interrupcoes desligadas: a tela congela sem nenhuma
// mensagem. Estas versoes registram o motivo como LogPanic, que o PanicHandler
// mostra na tela antes de parar.
extern "C" void __assert_func(const char* file, int line, const char* func, const char* expr)
{
	CLogger::Get()->Write("assert", LogPanic, "%s:%d %s(): %s", file ? file : "?", line,
	                      func ? func : "?", expr ? expr : "?");
	for (;;) {}
}

extern "C" void abort(void)
{
	CLogger::Get()->Write("libc", LogPanic, "abort() chamado");
	for (;;) {}
}

extern "C" void _exit(int rc)
{
	CLogger::Get()->Write("libc", LogPanic, "_exit(%d) chamado", rc);
	for (;;) {}
}
