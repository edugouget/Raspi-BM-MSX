// MSXPi - imagens .dsk como unidades do FatFs (ver dskimage.h)
#include "dskimage.h"
#include "textscreen.h"

#include <fatfs/ff.h>
#include <fatfs/diskio.h>

#include <cstring>

namespace {

constexpr int PDRV0 = FF_VOLUMES - DSK_SLOTS; // unidades fisicas das imagens

struct Slot {
	std::string file;
	FIL fil;
	FATFS fs;
	DskPart part{};
	bool ro = false;
	uint8_t boot[512];  // setor de boot como o FatFs o ve (nunca e gravado)
};
Slot g_slot[DSK_SLOTS];

unsigned rd16(const uint8_t* p) { return p[0] | p[1] << 8; }
uint32_t rd32(const uint8_t* p) { return rd16(p) | uint32_t(rd16(p + 2)) << 16; }
void wr16(uint8_t* p, unsigned v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }

bool readAt(FIL* f, uint32_t sector, uint8_t* buf)
{
	UINT got = 0;
	return f_lseek(f, FSIZE_t(sector) * 512) == FR_OK && f_read(f, buf, 512, &got) == FR_OK && got == 512;
}

// tabela de formato (BPB) com valores possiveis para FAT12/16?
bool goodBpb(const uint8_t* b)
{
	unsigned spc = b[13];
	uint32_t total = rd16(b + 19) ? rd16(b + 19) : rd32(b + 32);
	return rd16(b + 11) == 512 && spc && !(spc & (spc - 1)) && rd16(b + 14) && (b[16] == 1 || b[16] == 2) &&
	       rd16(b + 17) && rd16(b + 17) % 16 == 0 && total >= 128 && rd16(b + 22);
}

// Disquetes do MSX-DOS 1 podem nao ter BPB: o formato vem do byte de midia (FAT)
bool bpbFromMedia(const uint8_t* fat, uint32_t sectors, uint8_t* b)
{
	static const struct { uint8_t spc, root; uint16_t total; uint8_t fatsz, spt, heads; } M[8] = {
		{2, 112, 720, 2, 9, 1}, {2, 112, 1440, 3, 9, 2}, {2, 112, 640, 1, 8, 1}, {2, 112, 1280, 2, 8, 2},
		{1, 64, 360, 2, 9, 1},  {2, 112, 720, 2, 9, 2},  {1, 64, 320, 1, 8, 1},  {2, 112, 640, 1, 8, 2}};
	if (fat[0] < 0xF8 || fat[1] != 0xFF || fat[2] != 0xFF) return false;
	const auto& m = M[fat[0] - 0xF8];
	if (sectors < m.total) return false;
	wr16(b + 11, 512); b[13] = m.spc; wr16(b + 14, 1); b[16] = 2; wr16(b + 17, m.root);
	wr16(b + 19, m.total); b[21] = fat[0]; wr16(b + 22, m.fatsz); wr16(b + 24, m.spt); wr16(b + 26, m.heads);
	return true;
}

// Le o setor de boot do volume e deixa-o aceitavel para o FatFs
bool loadBoot(FIL* f, const DskPart& p, uint8_t* b)
{
	uint8_t fat[512];
	if (!readAt(f, p.start, b)) return false;
	if (!goodBpb(b)) {
		if (p.start != 0 || !readAt(f, 1, fat) || !bpbFromMedia(fat, p.count, b)) return false;
	}
	b[0] = 0xEB; // ha disquetes com outro byte aqui; o FatFs exige um salto
	return true;
}

std::string lowerS(std::string s)
{
	for (auto& c : s) c = char(tolower((unsigned char)c));
	return s;
}

// o cartao e a unidade padrao: "SD:/x" e "/x" sao o mesmo arquivo
std::string norm(const std::string& p)
{
	std::string s = lowerS(p);
	return s.compare(0, 3, "sd:") == 0 ? s.substr(3) : s;
}

} // namespace

// ---- chamados pelo diskio.cpp do FatFs para as unidades das imagens
extern "C" int msxpi_image_status(unsigned char pdrv)
{
	const Slot& s = g_slot[pdrv - PDRV0];
	return s.file.empty() ? STA_NOINIT : s.ro ? STA_PROTECT : 0;
}

extern "C" int msxpi_image_read(unsigned char pdrv, unsigned char* buf, unsigned long long sector, unsigned count)
{
	Slot& s = g_slot[pdrv - PDRV0];
	if (s.file.empty() || sector + count > s.part.count) return 1;
	UINT got = 0, want = count * 512;
	if (f_lseek(&s.fil, (FSIZE_t(s.part.start) + sector) * 512) != FR_OK ||
	    f_read(&s.fil, buf, want, &got) != FR_OK || got != want) return 1;
	if (sector == 0) memcpy(buf, s.boot, 512);
	return 0;
}

extern "C" int msxpi_image_write(unsigned char pdrv, const unsigned char* buf, unsigned long long sector, unsigned count)
{
	Slot& s = g_slot[pdrv - PDRV0];
	// nunca grava o setor de boot nem aumenta o arquivo
	if (s.file.empty() || s.ro || sector == 0 || sector + count > s.part.count) return 1;
	UINT put = 0, want = count * 512;
	return f_lseek(&s.fil, (FSIZE_t(s.part.start) + sector) * 512) != FR_OK ||
	       f_write(&s.fil, buf, want, &put) != FR_OK || put != want;
}

// ---- API
std::vector<DskPart> dsk_partitions(const std::string& file, std::string& err)
{
	std::vector<DskPart> v;
	FIL f;
	if (f_open(&f, file.c_str(), FA_READ) != FR_OK) { err = "nao foi possivel abrir a imagem"; return v; }
	uint32_t total = uint32_t(f_size(&f) / 512);
	uint8_t b[512], mbr[512];
	if (loadBoot(&f, {0, total}, b)) v.push_back({0, total});
	else if (readAt(&f, 0, mbr) && mbr[510] == 0x55 && mbr[511] == 0xAA) {
		auto add = [&](uint32_t start, uint32_t count) {
			if (!start || start >= total || v.size() >= 26) return;
			if (!count || count > total - start) count = total - start;
			if (loadBoot(&f, {start, count}, b)) v.push_back({start, count});
		};
		for (int i = 0; i < 4; ++i) {
			const uint8_t* e = mbr + 446 + i * 16;
			uint32_t start = rd32(e + 8), count = rd32(e + 12);
			if (e[4] != 5 && e[4] != 0x0F) { if (e[4]) add(start, count); continue; }
			// estendida: lista encadeada de particoes logicas
			uint32_t ext = start, at = start;
			for (int n = 0; n < 64 && at && at < total; ++n) {
				uint8_t t[512];
				if (!readAt(&f, at, t) || t[510] != 0x55 || t[511] != 0xAA) break;
				if (t[446 + 4]) add(at + rd32(t + 446 + 8), rd32(t + 446 + 12));
				uint32_t next = t[462 + 4] ? rd32(t + 462 + 8) : 0;
				at = next ? ext + next : 0;
			}
		}
	}
	f_close(&f);
	if (v.empty()) err = "a imagem nao tem arquivos do MSX-DOS (jogo com formato proprio ou disco nao formatado)";
	return v;
}

int dsk_mount(const std::string& file, const DskPart& part, bool readOnly, std::string& err)
{
	int i = 0;
	while (i < DSK_SLOTS && !g_slot[i].file.empty()) ++i;
	if (i == DSK_SLOTS) { err = "ja ha duas imagens abertas"; return -1; }
	Slot& s = g_slot[i];
	s.ro = readOnly;
	FRESULT r = f_open(&s.fil, file.c_str(), FA_READ | (readOnly ? 0 : FA_WRITE));
	if (r == FR_DENIED && !readOnly) { s.ro = true; r = f_open(&s.fil, file.c_str(), FA_READ); } // arquivo so de leitura
	if (r != FR_OK) { err = "nao foi possivel abrir a imagem"; return -1; }
	s.part = part;
	s.file = file;
	if (loadBoot(&s.fil, part, s.boot)) {
		std::string drv = dsk_root(i);
		drv.pop_back();
		r = f_mount(&s.fs, drv.c_str(), 1);
		if (r == FR_OK) return i;
		f_mount(nullptr, drv.c_str(), 0);
	}
	f_close(&s.fil);
	s.file.clear();
	err = "o sistema de arquivos da imagem esta danificado ou nao e FAT12/FAT16";
	return -1;
}

void dsk_unmount(int i)
{
	if (i < 0 || i >= DSK_SLOTS || g_slot[i].file.empty()) return;
	std::string drv = dsk_root(i);
	drv.pop_back();
	f_mount(nullptr, drv.c_str(), 0);
	f_close(&g_slot[i].fil);
	g_slot[i].file.clear();
}

int dsk_index(const std::string& p)
{
	if (p.size() < 5 || strncasecmp(p.c_str(), "DSK", 3) != 0 || p[4] != ':') return -1;
	int i = p[3] - '1';
	return i >= 0 && i < DSK_SLOTS ? i : -1;
}

std::string dsk_root(int i) { return "DSK" + std::to_string(i + 1) + ":/"; }
const std::string& dsk_file(int i) { return g_slot[i].file; }
bool dsk_readonly(int i) { return g_slot[i].ro; }

bool dsk_in_use(const std::string& path)
{
	std::string p = norm(path);
	for (auto& s : g_slot) {
		if (s.file.empty()) continue;
		std::string f = norm(s.file);
		if (f == p || (f.size() > p.size() && f.compare(0, p.size(), p) == 0 && (p.back() == '/' || f[p.size()] == '/'))) return true;
	}
	return false;
}

std::string dsk_fix_name(const std::string& path)
{
	if (dsk_index(path) < 0) return path;
	size_t cut = path.rfind('/') + 1;
	std::string dir = path.substr(0, cut);
	std::u32string name = txt::fromOem(path.substr(cut));
	if (name.empty() || name == U"." || name == U"..") return path;
	static const char* const base = "AAAAAAACEEEEIIIIDNOOOOOXOUUUUYTSAAAAAAACEEEEIIIIDNOOOOO-OUUUUYTY"; // U+00C0..U+00FF
	bool changed = false;
	std::string body, ext;
	size_t dot = name.rfind(U'.');
	if (dot == 0) dot = std::u32string::npos;
	for (size_t i = 0; i < name.size(); ++i) {
		char32_t c = name[i];
		if (i == dot) continue;
		char o;
		if (c == U' ' || c == U'.') { changed = true; continue; }
		if (c >= 0xC0 && c <= 0xFF) { o = base[c - 0xC0]; changed = true; }
		else if (c > 126 || c < 33 || strchr("\"*+,/:;<=>?[\\]|", int(c))) { o = '_'; changed = true; }
		else o = char(toupper(int(c)));
		(dot != std::u32string::npos && i > dot ? ext : body) += o;
	}
	if (ext.size() > 3) { ext.resize(3); changed = true; }
	if (body.empty()) { body = "ARQUIVO"; changed = true; }
	if (body.size() > 8) changed = true;
	std::string suffix = ext.empty() ? "" : "." + ext;
	if (!changed) return dir + body + suffix;
	// nome alterado: nao pode cair em cima de outro arquivo
	FILINFO fi;
	if (body.size() <= 8 && f_stat((dir + body + suffix).c_str(), &fi) != FR_OK) return dir + body + suffix;
	for (int n = 1; n < 1000; ++n) {
		std::string t = "~" + std::to_string(n);
		std::string p = dir + body.substr(0, 8 - t.size()) + t + suffix;
		if (f_stat(p.c_str(), &fi) != FR_OK) return p;
	}
	return dir + body.substr(0, 8) + suffix;
}
