// MSXPi - gerenciador de arquivos em dois paineis (estilo Norton/Midnight
// Commander), em tela cheia com o teclado USB. Copia, move, renomeia e apaga
// arquivos e pastas inteiras (com marcacao de varios itens), mostra arquivos em
// texto ou hexadecimal, busca por nome, abre o editor de texto e insere ROMs,
// disquetes e fitas no MSX.
#include "acervo.h"
#include "zipfile.h"
#include "editor.h"
#include "config.h"
#include "dskimage.h"
#include "input.h"
#include "menu.h"
#include "sdcache.h"
#include "textscreen.h"

#include <fatfs/ff.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace txt;

namespace {

// ---------------------------------------------------------------- utilidades
std::string lower(std::string s)
{
	for (auto& c : s) c = char(tolower((unsigned char)c));
	return s;
}

std::string extOf(const std::string& name)
{
	size_t dot = name.rfind('.');
	if (dot == std::string::npos || dot == 0) return "";
	return lower(name.substr(dot + 1));
}

bool isTextExt(const std::string& e)
{
	static const char* const exts[] = {"ini", "xml", "txt", "md", "tcl", "cfg", "conf", "log", "json", "csv",
	                                   "htm", "html", "css", "js", "bas", "asc", "asm", "mac", "c", "h", "cpp",
	                                   "py", "sh", "bat", "dtd", "xsl", "lst", "nfo", "diz", "me", ""};
	for (auto x : exts) if (e == x) return true;
	return false;
}

bool isRomExt(const std::string& e) { return e == "rom" || e == "mx1" || e == "mx2" || e == "ri" || e == "col"; }
bool isDiskExt(const std::string& e) { return e == "dsk" || e == "di1" || e == "di2" || e == "dmk" || e == "xsa"; }
bool isImageExt(const std::string& e) { return isDiskExt(e) || e == "img"; }
bool isTapeExt(const std::string& e) { return e == "cas" || e == "wav" || e == "tsx"; }

std::string fmtSize(uint64_t n)
{
	char b[32];
	if (n < 10000) snprintf(b, sizeof b, "%u", unsigned(n));
	else if (n < 10000ull * 1024) snprintf(b, sizeof b, "%uK", unsigned((n + 1023) / 1024));
	else if (n < 10000ull * 1048576) snprintf(b, sizeof b, "%uM", unsigned((n + 1048575) / 1048576));
	else snprintf(b, sizeof b, "%uG", unsigned((n + (1ull << 30) - 1) >> 30));
	return b;
}

std::string fmtBytes(uint64_t n)
{
	char b[48];
	if (n < 1024) snprintf(b, sizeof b, "%u bytes", unsigned(n));
	else if (n < 1048576) snprintf(b, sizeof b, "%.1f KB", double(n) / 1024);
	else if (n < (1ull << 30)) snprintf(b, sizeof b, "%.1f MB", double(n) / 1048576);
	else snprintf(b, sizeof b, "%.2f GB", double(n) / (1ull << 30));
	return b;
}

std::string fmtDate(WORD d, WORD t)
{
	char b[24];
	if (!d) return "";
	snprintf(b, sizeof b, "%02u/%02u/%02u %02u:%02u", d & 31, (d >> 5) & 15, (1980 + (d >> 9)) % 100, t >> 11, (t >> 5) & 63);
	return b;
}

std::string fatErr(FRESULT r)
{
	switch (r) {
	case FR_OK: return "ok";
	case FR_EXIST: return "ja existe";
	case FR_NO_FILE: return "arquivo nao encontrado";
	case FR_NO_PATH: return "pasta nao encontrada";
	case FR_DENIED: return "acesso negado (pasta nao vazia, somente leitura ou disco cheio)";
	case FR_INVALID_NAME: return "nome invalido";
	case FR_WRITE_PROTECTED: return "protegido contra gravacao";
	case FR_INVALID_DRIVE: return "unidade invalida";
	case FR_NOT_READY: return "unidade nao esta pronta";
	case FR_DISK_ERR: return "erro de leitura/gravacao no disco";
	default: return "erro FatFs " + std::to_string(int(r));
	}
}

// "SD:/msxpi" -> "SD:"; "/msxpi" -> ""
std::string driveOf(const std::string& p)
{
	size_t c = p.find(':');
	return c != std::string::npos && c < p.find('/') ? p.substr(0, c + 1) : "";
}

bool isRoot(const std::string& p) { return p == "/" || (p.size() >= 2 && p.compare(p.size() - 2, 2, ":/") == 0); }

std::string join(const std::string& dir, const std::string& name) { return isRoot(dir) ? dir + name : dir + "/" + name; }

std::string baseName(const std::string& p) { size_t s = p.rfind('/'); return s == std::string::npos ? p : p.substr(s + 1); }

std::string parentOf(const std::string& p)
{
	if (isRoot(p)) return p;
	size_t s = p.rfind('/');
	if (s == std::string::npos) return p;
	std::string up = p.substr(0, s);
	if (up.empty() || up.back() == ':') up += "/";
	return up;
}

// coringas * e ? (sem diferenciar maiusculas)
bool wildMatch(const char* p, const char* s)
{
	for (; *p; ++p, ++s) {
		if (*p == '*') {
			while (p[1] == '*') ++p;
			if (!p[1]) return true;
			for (; *s; ++s) if (wildMatch(p + 1, s)) return true;
			return false;
		}
		if (!*s) return false;
		if (*p != '?' && tolower((unsigned char)*p) != tolower((unsigned char)*s)) return false;
	}
	return !*s;
}

std::u32string show(const std::string& oem) { return fromOem(oem); }
std::string showU(const std::string& oem) { return toUtf8(fromOem(oem)); }

// caminho para a tela: dentro de uma imagem mostra o arquivo .dsk
std::string showPath(const std::string& p)
{
	int z = zip_index(p);
	if (z >= 0) {
		std::string in = p.substr(std::min(p.size(), p.find("/zip" + std::to_string(z + 1)) + 5));
		return showU(baseName(zip_file(z)) + " > " + (in.empty() ? "/" : in));
	}
	int i = dsk_index(p);
	return showU(i < 0 || dsk_file(i).empty() ? p : baseName(dsk_file(i)) + " > " + p.substr(5));
}

bool inUse(const std::string& p) { return dsk_in_use(p) || zip_in_use(p); }

// ---------------------------------------------------------------- painel
struct Entry {
	std::string name;   // OEM (pagina de codigo do FatFs)
	bool dir = false;
	FSIZE_t size = 0;
	WORD fdate = 0, ftime = 0;
	BYTE attr = 0;
	bool marked = false;
};

enum Sort { BY_NAME, BY_EXT, BY_SIZE, BY_DATE };
const char* const kSortName[] = {"nome", "extensao", "tamanho", "data"};

struct Panel {
	std::string path;
	std::vector<Entry> items;
	size_t cur = 0, top = 0;
	int sort = BY_NAME;
	bool hidden = false;
	std::string err;

	void Load(const std::string& keep = "")
	{
		std::string sel = !keep.empty() ? keep : (cur < items.size() ? items[cur].name : "");
		items.clear();
		err.clear();
		if (!isRoot(path) || dsk_index(path) >= 0) items.push_back({"..", true});
		DIR d;
		FILINFO fi;
		FRESULT r = f_opendir(&d, path.c_str());
		if (r != FR_OK) { err = "nao foi possivel abrir: " + fatErr(r); cur = top = 0; return; }
		std::vector<Entry> dirs, files;
		while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
			if (!hidden && (fi.fattrib & (AM_HID | AM_SYS))) continue;
			std::string n = fi.fname;
			if (!hidden && (n[0] == '.' || (n.size() > 5 && n.compare(n.size() - 5, 5, ".~tmp") == 0))) continue;
			Entry e{n, (fi.fattrib & AM_DIR) != 0, fi.fsize, fi.fdate, fi.ftime, fi.fattrib};
			(e.dir ? dirs : files).push_back(e);
		}
		f_closedir(&d);
		auto byName = [](const Entry& a, const Entry& b) { return lower(a.name) < lower(b.name); };
		auto cmp = [&](const Entry& a, const Entry& b) {
			switch (sort) {
			case BY_EXT: { auto ea = extOf(a.name), eb = extOf(b.name); return ea != eb ? ea < eb : byName(a, b); }
			case BY_SIZE: return a.size != b.size ? a.size > b.size : byName(a, b);
			case BY_DATE: { uint32_t ta = (uint32_t(a.fdate) << 16) | a.ftime, tb = (uint32_t(b.fdate) << 16) | b.ftime;
			                return ta != tb ? ta > tb : byName(a, b); }
			default: return byName(a, b);
			}
		};
		std::sort(dirs.begin(), dirs.end(), cmp);
		std::sort(files.begin(), files.end(), cmp);
		items.insert(items.end(), dirs.begin(), dirs.end());
		items.insert(items.end(), files.begin(), files.end());
		cur = 0;
		for (size_t i = 0; i < items.size(); ++i) if (items[i].name == sel) { cur = i; break; }
	}

	size_t Marked() const { size_t n = 0; for (auto& e : items) n += e.marked; return n; }
	uint64_t MarkedBytes() const { uint64_t n = 0; for (auto& e : items) if (e.marked && !e.dir) n += e.size; return n; }

	// itens marcados, ou o do cursor
	std::vector<Entry> Targets() const
	{
		std::vector<Entry> v;
		for (auto& e : items) if (e.marked) v.push_back(e);
		if (v.empty() && cur < items.size() && items[cur].name != "..") v.push_back(items[cur]);
		return v;
	}
};

// ---------------------------------------------------------------- operacoes
// Copia/move/apaga com barra de progresso; Esc cancela.
class Job
{
public:
	Job(Screen& s, KeyIn& k, const char* title) : scr(s), keys(k), title(title) {}

	uint64_t bytesTotal = 0, bytesDone = 0;
	unsigned filesTotal = 0, filesDone = 0;
	int overwrite = 0;      // 0 pergunta, 1 substitui todos, 2 pula todos
	bool cancelled = false;
	std::string error;      // primeira falha
	unsigned failures = 0;

	void Scan(const std::string& p, bool dir, FSIZE_t size)
	{
		if (!dir) { bytesTotal += size; ++filesTotal; return; }
		DIR d;
		FILINFO fi;
		if (f_opendir(&d, p.c_str()) != FR_OK) return;
		while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) Scan(join(p, fi.fname), fi.fattrib & AM_DIR, fi.fsize);
		f_closedir(&d);
	}

	void Fail(const std::string& what, FRESULT r)
	{
		++failures;
		if (error.empty()) error = what + ": " + fatErr(r);
	}

	bool CheckCancel()
	{
		int sc = keys.Next();
		if (sc == K_ESC) {
			if (Ask(scr, keys, "Cancelar a operacao? (S/N)", "sn") == 's') cancelled = true;
			Progress("", true);
		}
		return cancelled;
	}

	void Progress(const std::string& name, bool force = false)
	{
		uint64_t now = nowMs();
		if (!force && now - lastDraw < 120) return;
		lastDraw = now;
		unsigned cols = scr.Cols(), w = std::min(cols - 4, 70u), x = (cols - w) / 2, y = scr.Rows() / 2 - 3;
		for (unsigned r = 0; r < 6; ++r) { for (unsigned c = 0; c < w; ++c) scr.Char(x + c, y + r, U' ', WHITE, BLUE); }
		scr.Text(x + 2, y, " " + std::string(title) + " ", YELLOW, BLUE);
		if (!name.empty()) curName = name;
		std::u32string n = fromOem(curName);
		if (n.size() > w - 4) n = U"..." + n.substr(n.size() - (w - 7));
		scr.Text(x + 2, y + 2, n, WHITE, BLUE);
		unsigned barW = w - 4;
		unsigned fill = bytesTotal ? unsigned(uint64_t(barW) * std::min(bytesDone, bytesTotal) / bytesTotal)
		                           : (filesTotal ? barW * filesDone / filesTotal : 0);
		for (unsigned c = 0; c < barW; ++c) scr.Char(x + 2 + c, y + 3, c < fill ? U'#' : U'\u00B7', c < fill ? GREEN : GRAY, BLUE);
		char b[120];
		snprintf(b, sizeof b, "%u de %u arquivos   %s de %s   (Esc cancela)", filesDone, filesTotal,
		         fmtBytes(bytesDone).c_str(), fmtBytes(bytesTotal).c_str());
		scr.Text(x + 2, y + 4, std::string(b), GRAY, BLUE);
		idle();
	}

	// 1 = pode gravar, 0 = pular, -1 = cancelar
	int AskOverwrite(const std::string& dst)
	{
		if (overwrite == 1) return 1;
		if (overwrite == 2) return 0;
		char c = Ask(scr, keys, "\"" + showU(baseName(dst)) + "\" ja existe. Substituir? S sim  N nao  T todos  P pular todos  C cancelar", "sntpc");
		Progress("", true);
		switch (c) {
		case 's': return 1;
		case 't': overwrite = 1; return 1;
		case 'p': overwrite = 2; return 0;
		case 'n': return 0;
		default: cancelled = true; return -1;
		}
	}

	bool CopyFile(const std::string& src, const std::string& dst)
	{
		if (inUse(dst)) { Fail(showU(dst) + " (aberto no outro painel)", FR_DENIED); return false; }
		FILINFO si, di;
		if (f_stat(src.c_str(), &si) != FR_OK) { Fail(showU(src), FR_NO_FILE); return false; }
		if (f_stat(dst.c_str(), &di) == FR_OK) {
			if (di.fattrib & AM_DIR) { Fail(showU(dst), FR_EXIST); return false; }
			int a = AskOverwrite(dst);
			if (a <= 0) { bytesDone += si.fsize; ++filesDone; return a == 0; }
			f_chmod(dst.c_str(), 0, AM_RDO);
		}
		FIL in, out;
		FRESULT r = f_open(&in, src.c_str(), FA_READ);
		if (r != FR_OK) { Fail(showU(src), r); return false; }
		r = f_open(&out, dst.c_str(), FA_WRITE | FA_CREATE_ALWAYS);
		if (r != FR_OK) { f_close(&in); Fail(showU(dst), r); return false; }
		static u8 buf[64 * 1024];
		Progress(src);
		for (;;) {
			UINT got = 0, put = 0;
			r = f_read(&in, buf, sizeof buf, &got);
			if (r != FR_OK || got == 0) break;
			r = f_write(&out, buf, got, &put);
			if (r == FR_OK && put != got) r = FR_DENIED; // disco cheio
			if (r != FR_OK) break;
			bytesDone += got;
			Progress(src);
			if (CheckCancel()) break;
		}
		f_close(&in);
		FRESULT rc = f_close(&out);
		if (r == FR_OK) r = rc;
		if (r != FR_OK || cancelled) {
			f_unlink(dst.c_str()); // nao deixa copia pela metade
			if (r != FR_OK) Fail(showU(dst), r);
			return false;
		}
		f_utime(dst.c_str(), &si); // mantem a data original
		++filesDone;
		return true;
	}

	bool CopyTree(const std::string& src, const std::string& dst, bool dir)
	{
		if (cancelled) return false;
		if (!dir) return CopyFile(src, dst);
		std::string s = lower(src) + "/";
		if (lower(dst + "/").compare(0, s.size(), s) == 0) { Fail("nao da para copiar uma pasta para dentro dela mesma", FR_DENIED); return false; }
		FILINFO fi;
		FRESULT r = f_mkdir(dst.c_str());
		if (r != FR_OK && !(r == FR_EXIST && f_stat(dst.c_str(), &fi) == FR_OK && (fi.fattrib & AM_DIR))) { Fail(showU(dst), r); return false; }
		DIR d;
		r = f_opendir(&d, src.c_str());
		if (r != FR_OK) { Fail(showU(src), r); return false; }
		std::vector<std::pair<std::string, bool>> kids;
		while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) kids.push_back({fi.fname, (fi.fattrib & AM_DIR) != 0});
		f_closedir(&d);
		bool ok = true;
		for (auto& k : kids) {
			if (cancelled) return false;
			ok = CopyTree(join(src, k.first), dsk_fix_name(join(dst, k.first)), k.second) && ok;
		}
		if (f_stat(src.c_str(), &fi) == FR_OK) f_utime(dst.c_str(), &fi);
		return ok;
	}

	bool DeleteTree(const std::string& p, bool dir)
	{
		if (cancelled) return false;
		if (dir) {
			DIR d;
			FILINFO fi;
			FRESULT r = f_opendir(&d, p.c_str());
			if (r != FR_OK) { Fail(showU(p), r); return false; }
			std::vector<std::pair<std::string, bool>> kids;
			while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) kids.push_back({fi.fname, (fi.fattrib & AM_DIR) != 0});
			f_closedir(&d);
			for (auto& k : kids) if (!DeleteTree(join(p, k.first), k.second)) return false;
		}
		Progress(p);
		if (CheckCancel()) return false;
		f_chmod(p.c_str(), 0, AM_RDO);
		FRESULT r = f_unlink(p.c_str());
		if (r != FR_OK) { Fail(showU(p), r); return false; }
		if (!dir) ++filesDone;
		return true;
	}

private:
	Screen& scr;
	KeyIn& keys;
	const char* title;
	uint64_t lastDraw = 0;
	std::string curName;
};

// ---------------------------------------------------------------- visualizador
class Viewer
{
public:
	Viewer(Screen& s, KeyIn& k) : scr(s), keys(k) {}
	void Run(const std::string& path);

private:
	bool Index(bool force = false);
	void Draw();
	std::string ReadAt(uint64_t off, size_t n);
	bool Find(bool next);

	Screen& scr;
	KeyIn& keys;
	std::string path;
	FIL f;
	uint64_t size = 0;
	std::vector<uint32_t> lines; // inicio de cada linha (modo texto)
	bool hex = false;
	uint64_t top = 0;            // linha (texto) ou linha de 16 bytes (hex)
	unsigned left = 0;
	std::string find;
	uint64_t found = UINT64_MAX;
	std::string msg;
};

std::string Viewer::ReadAt(uint64_t off, size_t n)
{
	std::string s(n, '\0');
	UINT got = 0;
	if (f_lseek(&f, FSIZE_t(off)) != FR_OK || f_read(&f, s.data(), UINT(n), &got) != FR_OK) got = 0;
	s.resize(got);
	return s;
}

bool Viewer::Index(bool force)
{
	lines.clear();
	lines.push_back(0);
	if (size > 64u << 20) return false; // grande demais para indexar: so hexadecimal
	static char buf[32 * 1024];
	f_lseek(&f, 0);
	uint64_t off = 0;
	unsigned binary = 0;
	for (;;) {
		UINT got = 0;
		if (f_read(&f, buf, sizeof buf, &got) != FR_OK || !got) break;
		for (UINT i = 0; i < got; ++i) {
			if (buf[i] == '\n') lines.push_back(uint32_t(off + i + 1));
			else if (buf[i] == 0) ++binary;
		}
		off += got;
		if (!force && off == got && binary > 8) return false; // parece binario
	}
	if (lines.size() > 1 && lines.back() == size) lines.pop_back();
	return true;
}

bool Viewer::Find(bool next)
{
	if (find.empty()) return false;
	uint64_t start = found == UINT64_MAX ? (hex ? top * 16 : lines[size_t(std::min<uint64_t>(top, lines.size() - 1))])
	                                     : found + (next ? 1 : 0);
	static char buf[32 * 1024];
	std::string pat = lower(find);
	uint64_t off = start;
	while (off < size) {
		f_lseek(&f, FSIZE_t(off));
		UINT got = 0;
		if (f_read(&f, buf, sizeof buf, &got) != FR_OK || !got) break;
		std::string chunk = lower(std::string(buf, got));
		size_t p = chunk.find(pat);
		if (p != std::string::npos) {
			found = off + p;
			if (hex) top = found / 16;
			else top = uint64_t(std::upper_bound(lines.begin(), lines.end(), uint32_t(found)) - lines.begin() - 1);
			msg.clear();
			return true;
		}
		if (got < pat.size()) break;
		off += got - pat.size() + 1;
	}
	msg = "\"" + find + "\" nao encontrado";
	return false;
}

void Viewer::Draw()
{
	unsigned cols = scr.Cols(), rows = scr.Rows(), body = rows - 2;
	scr.Clear(BLACK);
	scr.FillRow(0, BLUE);
	char b[200];
	uint64_t maxTop = hex ? (size + 15) / 16 : lines.size();
	snprintf(b, sizeof b, " Ver: %s   %s   %s", showU(path).c_str(), fmtBytes(size).c_str(), hex ? "hexadecimal" : "texto");
	scr.Text(0, 0, std::string(b), WHITE, BLUE);
	if (hex) {
		std::string data = ReadAt(top * 16, size_t(body) * 16);
		for (unsigned r = 0; r < body && r * 16 < data.size(); ++r) {
			uint64_t off = top * 16 + r * 16;
			std::u32string l;
			snprintf(b, sizeof b, "%08llX  ", (unsigned long long)off);
			l += fromUtf8(b);
			std::u32string asc;
			for (unsigned i = 0; i < 16; ++i) {
				size_t k = r * 16 + i;
				if (k < data.size()) {
					unsigned char c = data[k];
					snprintf(b, sizeof b, "%02X ", c);
					l += fromUtf8(b);
					asc += (c >= 32 && c < 127) || c >= 0xA0 ? char32_t(c) : U'.';
				} else l += U"   ";
				if (i == 7) l += U' ';
			}
			scr.Text(0, 1 + r, l, GRAY, BLACK);
			scr.Text(unsigned(l.size()) + 1, 1 + r, U"|" + asc + U"|", WHITE, BLACK);
			if (found != UINT64_MAX && found >= off && found < off + 16) {
				unsigned i = unsigned(found - off);
				snprintf(b, sizeof b, "%02X", (unsigned char)data[r * 16 + i]);
				scr.Text(10 + i * 3 + (i > 7), 1 + r, std::string(b), BLACK, YELLOW);
			}
		}
	} else {
		for (unsigned r = 0; r < body && top + r < lines.size(); ++r) {
			size_t i = size_t(top + r);
			uint64_t a = lines[i], e = i + 1 < lines.size() ? lines[i + 1] : size;
			std::string raw = ReadAt(a, size_t(std::min<uint64_t>(e - a, 4096)));
			while (!raw.empty() && (raw.back() == '\n' || raw.back() == '\r')) raw.pop_back();
			std::u32string u = fromUtf8(raw);
			std::u32string vis;
			for (char32_t c : u) {
				if (c == U'\t') { do vis += U' '; while (vis.size() % 4); }
				else vis += c < 32 ? U'\u00B7' : c;
			}
			scr.Text(0, 1 + r, left < vis.size() ? vis.substr(left, cols) : U"", WHITE, BLACK);
		}
	}
	unsigned sr = rows - 1;
	scr.FillRow(sr, BAR);
	uint64_t pct = maxTop ? std::min<uint64_t>(100, (top + body) * 100 / maxTop) : 100;
	snprintf(b, sizeof b, " %s %llu/%llu  %u%%", hex ? "linha" : "linha", (unsigned long long)top + 1, (unsigned long long)maxTop, unsigned(pct));
	unsigned n = scr.Text(0, sr, std::string(b), WHITE, BAR);
	scr.Text(n + 2, sr, !msg.empty() ? msg : std::string("F4/H texto/hex  F7 ou / busca  F3/N proxima  F10/Esc sai"),
	         !msg.empty() ? YELLOW : CYAN, BAR);
}

void Viewer::Run(const std::string& p)
{
	path = p;
	FILINFO fi;
	if (f_stat(path.c_str(), &fi) != FR_OK || f_open(&f, path.c_str(), FA_READ) != FR_OK) return;
	size = fi.fsize;
	hex = !Index();
	bool indexed = !hex;
	bool canText = size <= 64u << 20;
	keys.Reset();
	bool dirty = true;
	for (;;) {
		if (dirty) { Draw(); dirty = false; }
		int sc = keys.Next();
		if (sc < 0) { idle(); continue; }
		dirty = true;
		msg.clear();
		unsigned body = scr.Rows() - 2;
		uint64_t maxTop = hex ? (size + 15) / 16 : lines.size();
		uint64_t last = maxTop > body ? maxTop - body : 0;
		char32_t ch = keys.Char(sc);
		if (sc == K_ESC || sc == K_F10 || sc == letter('q')) break;
		else if (sc == K_UP) { if (top) --top; }
		else if (sc == K_DOWN || sc == K_ENTER) { if (top < last) ++top; }
		else if (sc == K_PGUP) top = top > body ? top - body : 0;
		else if (sc == K_PGDN || ch == U' ') top = std::min(last, top + body);
		else if (sc == K_HOME) { top = 0; left = 0; }
		else if (sc == K_END) top = last;
		else if (sc == K_LEFT) left = left > 8 ? left - 8 : 0;
		else if (sc == K_RIGHT) { if (!hex) left += 8; }
		else if (sc == 0x3D || ch == U'h' || ch == U'H') { // F4
			if (!hex) { top = lines[size_t(std::min<uint64_t>(top, lines.size() - 1))] / 16; hex = true; }
			else if (canText) {
				if (!indexed) { Index(true); indexed = true; }
				top = uint64_t(std::upper_bound(lines.begin(), lines.end(), uint32_t(top * 16)) - lines.begin() - 1);
				hex = false;
			} else msg = "arquivo grande demais para o modo texto";
		}
		else if (sc == 0x40 || ch == U'/' || (keys.ctrl && sc == letter('f'))) { // F7
			std::u32string v = fromUtf8(find);
			Draw();
			if (PromptLine(scr, keys, "Buscar: ", v) && !v.empty()) { find = toUtf8(v); found = UINT64_MAX; Find(false); }
		}
		else if (sc == 0x3C || ch == U'n') Find(true); // F3
	}
	f_close(&f);
	msxpi_input_flush();
}

// ---------------------------------------------------------------- gerenciador
class Manager
{
public:
	void Run(const std::string& start, MenuHost* host);

private:
	Panel& A() { return p[active]; }
	Panel& B() { return p[1 - active]; }
	void Draw();
	void DrawPanel(int i, unsigned x0, unsigned w);
	void Status(const std::string& m, uint16_t c = GREEN) { msg = m; msgColor = c; }
	void Enter();
	void Open(const Entry& e);
	void Loop();
	void Up();
	bool OpenImage(const std::string& file);
	bool OpenZip(const std::string& file);
	void ExtractZip(const std::string& file);
	void MakeZip();
	ZipPoll Poll(Job& job);
	bool CloseZips(bool all);
	void CloseImages(bool all);
	bool Busy(const std::vector<Entry>& items);
	void CopyMove(bool move);
	void Delete();
	void Rename();
	void MkDir();
	void NewFile();
	void Info();
	void Help();
	void SelectPattern(int mode);
	void SearchFiles();
	void ChooseDrive();
	void GoTo();
	void ReloadBoth();
	std::string FreeSpace(const std::string& path);
	void MsxInsert(const std::string& cmd, const std::string& path, const char* where);

	Screen scr;
	KeyIn keys;
	MenuHost* host = nullptr;
	Panel p[2];
	// imagem aberta que estava no MSX: comando que a devolve ao fechar
	struct { std::string cmd; bool hd = false; } back[DSK_SLOTS];
	int active = 0;
	bool started = false;
	std::string msg;
	uint16_t msgColor = GREEN;
	std::string typed;
	uint64_t typedAt = 0;
	std::string lastPattern = "*.*";
};

std::string Manager::FreeSpace(const std::string& path)
{
	std::string drv = driveOf(path);
	FATFS* fs;
	DWORD fre;
	if (f_getfree(drv.empty() ? "" : drv.c_str(), &fre, &fs) != FR_OK) return "";
	uint64_t csz = uint64_t(fs->csize) * 512;
	return fmtBytes(uint64_t(fre) * csz) + " livres de " + fmtBytes(uint64_t(fs->n_fatent - 2) * csz);
}

void Manager::ReloadBoth()
{
	p[0].Load();
	p[1].Load();
}

void Manager::DrawPanel(int i, unsigned x0, unsigned w)
{
	Panel& P = p[i];
	bool act = i == active;
	unsigned rows = scr.Rows();
	unsigned listRows = rows - 5;
	if (P.cur < P.top) P.top = P.cur;
	if (P.cur >= P.top + listRows) P.top = P.cur - listRows + 1;
	// titulo do painel: caminho
	std::u32string title = U" " + fromUtf8(showPath(P.path)) + U" ";
	if (title.size() > w) title = U" ..." + title.substr(title.size() - (w - 4));
	for (unsigned c = 0; c < w; ++c) scr.Char(x0 + c, 1, U' ', WHITE, act ? SEL : BAR);
	scr.Text(x0, 1, title, act ? YELLOW : WHITE, act ? SEL : BAR);
	bool wide = w >= 46;
	unsigned dateW = wide ? 14 : 0, sizeW = 7;
	unsigned nameW = w - 2 - sizeW - 1 - (wide ? dateW + 1 : 0);
	for (unsigned r = 0; r < listRows; ++r) {
		unsigned row = 2 + r;
		size_t k = P.top + r;
		bool here = act && k == P.cur;
		uint16_t bg = here ? CYAN : BLACK;
		for (unsigned c = 0; c < w; ++c) scr.Char(x0 + c, row, U' ', WHITE, bg);
		if (k >= P.items.size()) continue;
		const Entry& e = P.items[k];
		uint16_t fg = e.marked ? YELLOW : e.dir ? WHITE : (e.attr & AM_HID) ? DGRAY
		            : isRomExt(extOf(e.name)) || isDiskExt(extOf(e.name)) ? GREEN : extOf(e.name) == "zip" ? CYAN : isTextExt(extOf(e.name)) ? GRAY : 0xAD55;
		if (here) fg = e.marked ? RED : BLACK;
		std::u32string n = (e.dir && e.name != ".." ? U"/" : U"") + show(e.name);
		if (n.size() > nameW) n = n.substr(0, nameW - 1) + U"~";
		scr.Char(x0, row, e.marked ? U'*' : U' ', fg, bg);
		scr.Text(x0 + 1, row, n, fg, bg);
		std::string sz = e.name == ".." ? "<ACIMA>" : e.dir ? "<PASTA>" : fmtSize(e.size);
		scr.Text(x0 + 1 + nameW + 1 + (sizeW - unsigned(sz.size())), row, sz, fg, bg);
		if (wide && e.name != "..") scr.Text(x0 + w - dateW - 1, row, fmtDate(e.fdate, e.ftime), fg, bg);
	}
	// rodape do painel
	unsigned fr = rows - 3;
	for (unsigned c = 0; c < w; ++c) scr.Char(x0 + c, fr, U' ', WHITE, BAR);
	std::string foot;
	if (size_t m = P.Marked()) foot = std::to_string(m) + " marcados, " + fmtBytes(P.MarkedBytes());
	else if (!P.err.empty()) foot = P.err;
	else if (P.cur < P.items.size()) {
		const Entry& e = P.items[P.cur];
		foot = e.name == ".." ? "pasta acima" : e.dir ? "pasta" : fmtBytes(e.size);
		if (e.name != "..") foot += "  " + fmtDate(e.fdate, e.ftime);
	}
	foot += "  [" + std::string(kSortName[P.sort]) + "]";
	scr.Text(x0 + 1, fr, foot, P.err.empty() ? WHITE : RED, BAR);
}

void Manager::Draw()
{
	unsigned cols = scr.Cols(), rows = scr.Rows();
	scr.FillRow(0, BLUE);
	scr.Text(0, 0, " Gerenciador de arquivos   Tab troca de painel   F1 ajuda", WHITE, BLUE);
	std::string fs = FreeSpace(A().path);
	scr.Text(cols > fs.size() + 1 ? cols - unsigned(fs.size()) - 1 : 0, 0, fs, CYAN, BLUE);
	unsigned w = cols / 2;
	DrawPanel(0, 0, w);
	DrawPanel(1, w, cols - w);
	for (unsigned r = 1; r < rows - 2; ++r) scr.Char(w, r, U'|', GRAY, r == 1 ? BAR : BLACK);
	unsigned sr = rows - 2;
	scr.FillRow(sr, BLACK);
	if (!msg.empty()) scr.Text(1, sr, msg, msgColor, BLACK);
	else if (!typed.empty()) scr.Text(1, sr, "busca: " + typed, YELLOW, BLACK);
	else if (int im = dsk_index(A().path); im >= 0)
		scr.Text(1, sr, dsk_readonly(im) ? "Dentro da imagem (so leitura): F5 copia para fora, F3 ver" :
		         "Dentro da imagem: F5 copiar, F4 editar, F6 mover, F7 pasta, F8 apagar. Backspace na raiz fecha", CYAN, BLACK);
	else if (zip_index(A().path) >= 0)
		scr.Text(1, sr, std::string("Dentro do .zip: F5 copiar, F4 editar, F6 mover, F8 apagar. Backspace na raiz fecha e pergunta se grava"), CYAN, BLACK);
	else if (host && host->Running()) scr.Text(1, sr, "Enter numa ROM, disquete ou fita: coloca no MSX", DGRAY, BLACK);
	scr.FillRow(rows - 1, BLACK);
	static const char* const fk[] = {"Ajuda", "Info", "Ver", "Editar", "Copiar", "Mover", "Pasta", "Apagar", "Ordem", "Sair"};
	unsigned x = 0, slot = cols / 10;
	for (int i = 0; i < 10; ++i) {
		std::string n = std::to_string(i + 1);
		scr.Text(x, rows - 1, n, WHITE, BLACK);
		scr.Text(x + unsigned(n.size()), rows - 1, std::string(fk[i]), BLACK, CYAN);
		x += slot;
	}
}

void Manager::Help()
{
	static const char* const lines[] = {
		"Gerenciador de arquivos do MSXPi",
		"",
		"  Tab            troca de painel              Ctrl+U   troca os paineis de lugar",
		"  Enter          abre pasta / arquivo         Backspace  pasta acima",
		"  Insert, Espaco marca/desmarca               + / - / *  marca por padrao, desmarca, inverte",
		"  Ctrl+A         marca todos                  letras   pula para o nome",
		"",
		"  F2  informacoes (tamanho de pastas, data, atributos, espaco livre)",
		"  F3  ver (texto ou hexadecimal)              F4  editar        Shift+F4  arquivo novo",
		"  F5  copiar para o outro painel              F6  mover / renomear",
		"  F7  nova pasta                              F8 ou Delete  apagar (pastas com tudo dentro)",
		"  F9  ordem: nome, extensao, tamanho, data    F10 ou Esc  sair",
		"",
		"  Ctrl+F  buscar arquivos pelo nome (* e ?) nesta pasta e nas de dentro",
		"  Ctrl+G  ir para uma pasta                   Ctrl+D  trocar de unidade (cartao SD / pendrive)",
		"  Ctrl+O  o outro painel vai para esta pasta  Ctrl+H  mostra/esconde arquivos ocultos",
		"  Ctrl+R  recarrega",
		"",
		"  Enter numa ROM (.rom .mx1 .mx2), disquete (.dsk .di1 .di2 .dmk .xsa) ou fita",
		"  (.cas .wav) coloca no MSX. Disquetes e HDs (.dsk .di1 .di2 .img): Enter e E, ou F4, abre a",
		"  imagem como pasta, para copiar, editar, renomear e apagar o que esta dentro.",
		"  .zip: Enter pergunta: E (ou F4) abre como pasta editavel, X extrai, ou usa direto no MSX.",
		"  Shift+F5 compacta os marcados num .zip. Ao fechar um .zip alterado, ele pergunta se grava.",
		"  Enter nos arquivos de texto abre o editor; nos outros, o visualizador.",
		"  Copias mantem a data original e podem ser canceladas com Esc.",
		"",
		"Aperte qualquer tecla para voltar.",
	};
	scr.Clear(BLACK);
	unsigned r = 1;
	for (auto l : lines) { scr.Text(1, r, std::string(l), r == 1 ? YELLOW : WHITE, BLACK); ++r; }
	for (;;) { int sc = keys.Next(); if (sc >= 0) break; idle(); }
}

void Manager::MsxInsert(const std::string& cmd, const std::string& path, const char* where)
{
	std::string err = host->Execute(cmd + " " + TclQuote(showU(path)));
	if (!err.empty()) { Status("Erro: " + err, RED); return; }
	Status(std::string("Colocado ") + where + ": " + showU(baseName(path)) + "   (F10 volta ao MSX)", GREEN);
}

void Manager::Open(const Entry& e)
{
	std::string path = join(A().path, e.name);
	std::string ext = extOf(e.name);
	bool inZip = zip_index(path) >= 0;
	bool inside = dsk_index(path) >= 0 || inZip;
	bool msx = host && host->Running() && !inside;
	if (inside && (isRomExt(ext) || isDiskExt(ext) || isTapeExt(ext)))
		Status("Para usar no MSX, copie antes para o cartao (F5).", YELLOW);
	if (msx && isRomExt(ext)) {
		Draw();
		char c = Ask(scr, keys, "ROM \"" + showU(e.name) + "\": A slot A   B slot B   V ver   (Esc cancela)", "abv");
		if (c == 'v') { Viewer(scr, keys).Run(path); return; }
		if (!c) return;
		MsxInsert(c == 'a' ? "carta" : "cartb", path, c == 'a' ? "no slot A" : "no slot B");
		if (msg.compare(0, 4, "Erro") != 0 && Ask(scr, keys, "Reiniciar o MSX para a ROM rodar? (S/N)", "sn") == 's') {
			host->Execute("reset");
			Status("ROM no slot e MSX reiniciado   (F10 volta ao MSX)");
		}
		return;
	}
	if (dsk_index(path) < 0 && isImageExt(ext)) {
		Draw();
		bool ins = msx && isDiskExt(ext);
		char c = Ask(scr, keys, "\"" + showU(e.name) + "\": E abrir/editar" + (ins ? "   A drive A   B drive B" : "") + "   V hexadecimal   (Esc cancela)", ins ? "eabv" : "ev");
		if (c == 'e') { OpenImage(path); return; }
		if (c == 'v') { Viewer(scr, keys).Run(path); return; }
		if (c && inUse(path)) { Status("A imagem esta aberta no outro painel: feche-a antes.", RED); return; }
		if (!c) return;
		MsxInsert(c == 'a' ? "diska" : "diskb", path, c == 'a' ? "no drive A" : "no drive B");
		return;
	}
	if (msx && isTapeExt(ext)) {
		Draw();
		if (Ask(scr, keys, "Colocar a fita \"" + showU(e.name) + "\" no MSX? (S/N)", "sn") == 's')
			MsxInsert("cassetteplayer insert", path, "no gravador");
		return;
	}
	if (ext == "zip" || (msx && ext == "gz")) { // o openMSX le o primeiro arquivo do .zip
		Draw();
		bool zip = ext == "zip", ok = true;
		char c = 0;
		std::string m = InsertZipAsk(scr, keys, msx ? host : nullptr, path, zip ? "E abrir  X extrair  V hexa" : "V hexa", zip ? "exv" : "v", &c, &ok);
		if (c == 'e') OpenZip(path);
		else if (c == 'x') ExtractZip(path);
		else if (c == 'v') Viewer(scr, keys).Run(path);
		else if (!m.empty()) Status(m, ok ? GREEN : RED);
		return;
	}
	if (isTextExt(ext) && e.size <= (2u << 20)) {
		RunTextEditor(path);
		keys.Reset();
		A().Load();
		return;
	}
	Viewer(scr, keys).Run(path);
}

// Pasta acima; na raiz de uma imagem, volta a pasta onde esta o .dsk
void Manager::Up()
{
	Panel& P = A();
	int i = dsk_index(P.path), z = zip_index(P.path);
	if (z >= 0 && P.path.size() <= zip_root(z).size()) { // sai do .zip
		std::string file = zip_file(z), was = P.path;
		P.path = parentOf(file);
		P.top = 0;
		P.Load(baseName(file));
		if (!CloseZips(false)) { P.path = was; P.Load("-"); return; }
		P.Load(baseName(file));
		return;
	}
	bool leave = i >= 0 && isRoot(P.path);
	if (isRoot(P.path) && !leave) return;
	std::string from = leave ? dsk_file(i) : P.path;
	P.path = parentOf(from);
	P.top = 0;
	if (leave) CloseImages(false);
	P.Load(baseName(from));
}

// Abre a imagem no painel ativo. Se ela estiver no MSX, sai de la enquanto e
// editada (o MSX guarda a FAT na memoria e estragaria o disco) e volta ao fechar.
bool Manager::OpenImage(const std::string& file)
{
	std::string ext = extOf(file);
	if (ext == "dmk" || ext == "xsa") { Status("Imagens ." + ext + " so podem ser usadas no MSX: abrir como pasta so com .dsk.", RED); return false; }
	for (int i = 0; i < DSK_SLOTS; ++i) {
		if (!dsk_file(i).empty() && lower(dsk_file(i)) == lower(file)) { // ja aberta no outro painel
			A().path = dsk_root(i); A().cur = A().top = 0; A().Load("-");
			return true;
		}
	}
	std::string cmd;
	bool hd = false, ro = false;
	std::string plain = lower(driveOf(file)) == "sd:" ? file.substr(3) : file;
	if (host && host->Running()) {
		for (const char* c : {"diska", "diskb", "hda", "hdb", "hdc", "hdd"}) {
			std::string r;
			if (!host->Execute(std::string("lindex [") + c + "] 1", &r).empty()) continue;
			if (lower(driveOf(r)) == "sd:") r = r.substr(3);
			if (lower(r) == lower(showU(plain))) { cmd = c; hd = c[0] == 'h'; break; }
		}
	}
	if (hd) {
		Draw();
		char c = Ask(scr, keys, "HD em uso pelo MSX: V so ver   E editar (desliga o MSX e religa ao fechar)", "ve");
		if (!c) return false;
		if (c == 'v') { ro = true; cmd.clear(); }
	}
	std::string media = cmd + " " + TclQuote(showU(plain));
	if (!cmd.empty()) {
		// o openMSX grava o que falta antes de soltar o arquivo
		std::string err = hd ? host->Execute("set power off") : host->Execute(cmd + " eject");
		if (err.empty() && hd) err = host->Execute(media);
		if (!err.empty()) { if (hd) host->Execute("set power on"); Status("Erro: " + err, RED); return false; }
	}
	std::string err;
	auto parts = dsk_partitions(file, err);
	int slot = -1;
	if (!parts.empty()) {
		size_t k = 0;
		if (parts.size() > 1) {
			std::string q = "Particao: ", acc;
			for (size_t i = 0; i < parts.size(); ++i) {
				acc += char('a' + i);
				q += std::string(1, char('A' + i)) + " " + fmtBytes(uint64_t(parts[i].count) * 512) + "   ";
			}
			Draw();
			char c = Ask(scr, keys, q + "(Esc cancela)", acc.c_str());
			k = c ? size_t(c - 'a') : parts.size();
			if (!c) err = "cancelado";
		}
		if (k < parts.size()) slot = dsk_mount(file, parts[k], ro, err);
	}
	if (slot < 0) {
		if (!cmd.empty()) { host->Execute(media); if (hd) host->Execute("set power on"); }
		Status("Nao abriu: " + err, RED);
		return false;
	}
	back[slot].cmd = cmd.empty() ? "" : media;
	back[slot].hd = hd;
	A().path = dsk_root(slot);
	A().cur = A().top = 0;
	A().Load("-");
	if (!cmd.empty()) Status(hd ? "MSX desligado enquanto o HD e editado; religa ao fechar a imagem."
	                            : "Disquete retirado do drive " + std::string(1, char(cmd.back() - 32)) + "; volta ao fechar a imagem.", YELLOW);
	return true;
}

ZipPoll Manager::Poll(Job& job)
{
	return [&job](uint64_t done, uint64_t total, const std::string& name) {
		job.bytesDone = done;
		job.bytesTotal = total;
		job.Progress(name);
		return !job.CheckCancel();
	};
}

bool Manager::OpenZip(const std::string& file)
{
	for (int i = 0; i < ZIP_SLOTS; ++i) {
		if (zip_file(i).empty() || lower(zip_file(i)) != lower(file)) continue;
		A().path = zip_root(i); A().cur = A().top = 0; A().Load("-"); // ja aberto
		return true;
	}
	Draw();
	Job job(scr, keys, "Abrindo o .zip");
	job.Progress(file, true);
	std::string err;
	int z = zip_mount(file, err, Poll(job));
	if (z < 0) { Status("Nao abriu: " + err, err == "cancelado" ? YELLOW : RED); return false; }
	A().path = zip_root(z);
	A().cur = A().top = 0;
	A().Load("-");
	return true;
}

void Manager::ExtractZip(const std::string& file)
{
	std::string stem = baseName(file);
	stem = stem.substr(0, stem.rfind('.'));
	while (!stem.empty() && (stem.back() == ' ' || stem.back() == '.')) stem.pop_back();
	std::u32string v = fromOem(join(B().path, stem));
	Draw();
	if (!PromptLine(scr, keys, "Extrair para a pasta: ", v) || v.empty()) return;
	std::string d = toOem(v);
	if (d[0] != '/' && driveOf(d).empty()) d = join(A().path, d);
	while (d.size() > 1 && d.back() == '/' && !isRoot(d)) d.pop_back();
	if (dsk_index(d) >= 0) { Status("Para por num disquete/HD: extraia no cartao e copie com F5 (os nomes mudam).", YELLOW); return; }
	FILINFO fi;
	if (isRoot(d) || f_stat(d.c_str(), &fi) == FR_OK) {
		if (!isRoot(d) && !(fi.fattrib & AM_DIR)) { Status("Ja existe um arquivo com esse nome.", RED); return; }
		if (Ask(scr, keys, "A pasta ja existe: arquivos de mesmo nome serao substituidos. Continuar? (S/N)", "sn") != 's') return;
	}
	Draw();
	Job job(scr, keys, "Extraindo");
	job.Progress(file, true);
	std::string err;
	unsigned n = 0;
	bool ok = zip_extract(file, d, n, err, Poll(job));
	ReloadBoth();
	if (ok) Status("Extraido: " + std::to_string(n) + (n == 1 ? " arquivo em " : " arquivos em ") + showPath(d));
	else Status(err == "cancelado" ? "Cancelado (" + std::to_string(n) + " arquivos extraidos)." : "Erro: " + err, err == "cancelado" ? YELLOW : RED);
}

// Shift+F5: compacta os itens marcados (ou o do cursor)
void Manager::MakeZip()
{
	Panel& S = A();
	auto items = S.Targets();
	if (items.empty()) return;
	if (dsk_index(B().path) >= 0 && dsk_readonly(dsk_index(B().path))) { Status("A imagem do outro painel esta aberta so para leitura.", RED); return; }
	std::string stem = items.size() == 1 ? items[0].name : isRoot(S.path) ? "arquivos" : baseName(S.path);
	if (items.size() == 1 && !items[0].dir && stem.rfind('.') != std::string::npos && stem.rfind('.')) stem = stem.substr(0, stem.rfind('.'));
	std::u32string v = fromOem(join(B().path, stem + ".zip"));
	Draw();
	if (!PromptLine(scr, keys, "Compactar " + (items.size() == 1 ? "\"" + showU(items[0].name) + "\"" : std::to_string(items.size()) + " itens") + " em: ", v) || v.empty()) return;
	std::string d = toOem(v);
	if (d[0] != '/' && driveOf(d).empty()) d = join(S.path, d);
	if (extOf(d) != "zip") d += ".zip";
	d = dsk_fix_name(d);
	FILINFO fi;
	if (f_stat(d.c_str(), &fi) == FR_OK) {
		if ((fi.fattrib & AM_DIR) || inUse(d)) { Status("\"" + showU(baseName(d)) + "\" e uma pasta ou esta aberto.", RED); return; }
		if (Ask(scr, keys, "\"" + showU(baseName(d)) + "\" ja existe. Substituir? (S/N)", "sn") != 's') return;
	}
	Draw();
	Job job(scr, keys, "Compactando");
	std::vector<std::string> names;
	for (auto& e : items) names.push_back(e.name);
	job.Progress("", true);
	std::string err;
	unsigned n = 0;
	if (!zip_create(d, S.path, names, n, err, Poll(job))) { ReloadBoth(); Status(err == "cancelado" ? "Cancelado." : "Erro: " + err, err == "cancelado" ? YELLOW : RED); return; }
	uint64_t in = job.bytesTotal;
	for (auto& e : S.items) e.marked = false;
	S.Load();
	B().Load(parentOf(d) == B().path ? baseName(d) : "");
	std::string out = f_stat(d.c_str(), &fi) == FR_OK ? fmtBytes(fi.fsize) : "?";
	Status("Criado " + showU(baseName(d)) + ": " + std::to_string(n) + (n == 1 ? " arquivo, " : " arquivos, ") + fmtBytes(in) + " -> " + out);
}

// Fecha os .zip que nenhum painel mostra (ou todos), perguntando se grava o que
// mudou. false = o usuario desistiu de fechar (Esc).
bool Manager::CloseZips(bool all)
{
	for (bool again = true; again;) { // de dentro para fora (.zip dentro de .zip)
		again = false;
		for (int i = 0; i < ZIP_SLOTS; ++i) {
			if (zip_file(i).empty()) continue;
			std::string file = zip_file(i);
			bool shown = false, parent = false;
			for (int k = 0; k < ZIP_SLOTS; ++k) if (k != i && !zip_file(k).empty() && zip_index(zip_file(k)) == i) parent = true;
			for (int k = 0; k < DSK_SLOTS; ++k) if (!dsk_file(k).empty() && zip_index(dsk_file(k)) == i) parent = true;
			if (parent) continue; // algo dentro dele ainda esta aberto
			for (auto& P : p) if (zip_index(P.path) == i) shown = true;
			if (shown && !all) continue;
			bool keep = false;
			if (zip_changed(i)) {
				char c = 0;
				Draw();
				c = Ask(scr, keys, "Gravar as alteracoes em \"" + showU(baseName(file)) + "\"? (S/N" + (all ? ")" : ", Esc continua aberto)"), "sn");
				if (!c && !all) return false;
				if (!c) { // saindo do gerenciador: Esc nao pode perder nada
					while (!c) c = Ask(scr, keys, "Gravar \"" + showU(baseName(file)) + "\" antes de sair? (S/N)", "sn");
				}
				if (c == 's') {
					Draw();
					Job job(scr, keys, "Gravando o .zip");
					job.Progress(file, true);
					std::string err;
					if (zip_save(i, err, Poll(job))) Status("Gravado: " + showU(baseName(file)));
					else { keep = true; Status("Erro ao gravar o .zip: " + err, RED); }
				} else Status("Alteracoes descartadas.", YELLOW);
			}
			for (auto& P : p) if (zip_index(P.path) == i) { P.path = parentOf(file); P.cur = P.top = 0; P.items.clear(); }
			std::string kept = zip_unmount(i, keep);
			if (keep) msg += "   Arquivos guardados em " + showU(kept);
			for (auto& P : p) if (!P.items.empty()) P.Load();
			again = true;
		}
	}
	return true;
}

// Fecha as imagens que nenhum painel mostra (ou todas, ao sair do gerenciador)
void Manager::CloseImages(bool all)
{
	for (int i = 0; i < DSK_SLOTS; ++i) {
		if (dsk_file(i).empty()) continue;
		std::string file = dsk_file(i);
		bool shown = false;
		for (auto& P : p) {
			if (dsk_index(P.path) != i) continue;
			if (all) { P.path = parentOf(file); P.cur = P.top = 0; P.items.clear(); }
			else shown = true;
		}
		if (shown) continue;
		dsk_unmount(i);
		sdcache_flush();
		if (!back[i].cmd.empty()) {
			std::string err = host->Execute(back[i].cmd);
			if (back[i].hd) host->Execute("set power on");
			if (!err.empty()) Status("Erro ao devolver a imagem ao MSX: " + err, RED);
			else Status(back[i].hd ? "HD devolvido e MSX religado." : "Disquete de volta ao drive.");
			back[i].cmd.clear();
		}
	}
}

// Nao deixa apagar/mover um .dsk (ou a pasta dele) enquanto esta aberto
bool Manager::Busy(const std::vector<Entry>& items)
{
	for (auto& e : items) {
		if (!inUse(join(A().path, e.name))) continue;
		Status("\"" + showU(e.name) + "\" esta aberto como pasta no outro painel: feche-o antes.", RED);
		return true;
	}
	return false;
}

void Manager::Enter()
{
	Panel& P = A();
	if (P.cur >= P.items.size()) return;
	Entry e = P.items[P.cur];
	if (e.name == "..") { Up(); return; }
	if (e.dir) { P.path = join(P.path, e.name); P.cur = P.top = 0; P.Load("-"); return; }
	Open(e);
}

void Manager::CopyMove(bool move)
{
	Panel& S = A();
	auto items = S.Targets();
	if (items.empty() || (move && Busy(items))) return;
	std::string what = items.size() == 1 ? "\"" + showU(items[0].name) + "\"" : std::to_string(items.size()) + " itens";
	std::u32string dest = fromOem(B().path);
	if (items.size() == 1 && move && B().path == S.path) dest = fromOem(items[0].name); // mesmo lugar: renomear
	Draw();
	if (!PromptLine(scr, keys, std::string(move ? "Mover " : "Copiar ") + what + " para: ", dest) || dest.empty()) return;
	std::string d = toOem(dest);
	if (d[0] != '/' && driveOf(d).empty()) d = join(S.path, d);
	while (d.size() > 1 && d.back() == '/' && !isRoot(d)) d.pop_back();
	// destino e uma pasta existente? entao os itens vao para dentro dela
	FILINFO fi;
	bool intoDir = isRoot(d) || (f_stat(d.c_str(), &fi) == FR_OK && (fi.fattrib & AM_DIR));
	if (!intoDir && items.size() > 1) { Status("Para varios itens o destino tem de ser uma pasta existente.", RED); return; }

	Draw(); // apaga a linha da pergunta
	Job job(scr, keys, move ? "Movendo" : "Copiando");
	for (auto& e : items) job.Scan(join(S.path, e.name), e.dir, e.size);
	job.Progress("", true);
	unsigned done = 0;
	for (auto& e : items) {
		if (job.cancelled) break;
		std::string src = join(S.path, e.name);
		std::string dst = dsk_fix_name(intoDir ? join(d, e.name) : d);
		if (lower(src) == lower(dst)) { job.Fail(showU(e.name), FR_EXIST); continue; }
		bool ok;
		if (move) {
			FILINFO di;
			bool exists = f_stat(dst.c_str(), &di) == FR_OK;
			if (exists && inUse(dst)) { job.Fail(showU(dst) + " (aberto no outro painel)", FR_DENIED); continue; }
			if (exists && !e.dir && !(di.fattrib & AM_DIR)) {
				int a = job.AskOverwrite(dst);
				if (a < 0) break;
				if (a == 0) continue;
				f_chmod(dst.c_str(), 0, AM_RDO);
				f_unlink(dst.c_str());
				exists = false;
			}
			FRESULT r = exists ? FR_EXIST : f_rename(src.c_str(), dst.c_str());
			if (r == FR_OK) { job.bytesDone += e.size; job.filesDone += e.dir ? 0 : 1; ok = true; }
			else if (driveOf(src) != driveOf(dst) || r == FR_EXIST) {
				// outra unidade (ou pasta que ja existe): copia e apaga a origem
				ok = job.CopyTree(src, dst, e.dir);
				if (ok && !job.cancelled) { unsigned f = job.filesDone; ok = job.DeleteTree(src, e.dir); job.filesDone = f; }
			} else { job.Fail(showU(e.name), r); ok = false; }
		} else ok = job.CopyTree(src, dst, e.dir);
		if (ok) {
			++done;
			for (auto& x : S.items) if (x.name == e.name) x.marked = false;
		}
	}
	sdcache_flush();
	std::string keep = intoDir ? "" : baseName(d);
	S.Load();
	B().Load(B().path == S.path || (!intoDir && parentOf(d) == B().path) ? keep : "");
	if (job.cancelled) Status("Cancelado. " + std::to_string(done) + " de " + std::to_string(items.size()) + " itens feitos.", YELLOW);
	else if (job.failures) Status("Erro: " + job.error + (job.failures > 1 ? " (e mais " + std::to_string(job.failures - 1) + ")" : ""), RED);
	else Status(std::string(move ? "Movido: " : "Copiado: ") + std::to_string(done) + (done == 1 ? " item, " : " itens, ") + fmtBytes(job.bytesDone) + ".");
}

void Manager::Delete()
{
	Panel& P = A();
	auto items = P.Targets();
	if (items.empty() || Busy(items)) return;
	Job job(scr, keys, "Apagando");
	unsigned dirs = 0;
	for (auto& e : items) { job.Scan(join(P.path, e.name), e.dir, e.size); dirs += e.dir; }
	std::string what = items.size() == 1 ? std::string(items[0].dir ? "a pasta" : "o arquivo") + " \"" + showU(items[0].name) + "\""
	                                     : std::to_string(items.size()) + " itens";
	std::string extra = dirs ? " e TUDO que esta dentro (" + std::to_string(job.filesTotal) + " arquivos, " + fmtBytes(job.bytesTotal) + ")" : "";
	Draw();
	if (Ask(scr, keys, "Apagar " + what + extra + "? Nao ha lixeira. (S/N)", "sn") != 's') return;
	Draw();
	job.bytesTotal = 0; // a barra conta arquivos
	job.Progress("", true);
	unsigned done = 0;
	for (auto& e : items) {
		if (job.cancelled) break;
		if (job.DeleteTree(join(P.path, e.name), e.dir)) ++done;
	}
	sdcache_flush();
	size_t keep = P.cur;
	P.Load();
	P.cur = std::min(keep, P.items.empty() ? 0 : P.items.size() - 1);
	if (B().path == P.path || B().path.compare(0, P.path.size(), P.path) == 0) B().Load();
	if (job.failures) Status("Erro: " + job.error, RED);
	else if (job.cancelled) Status("Cancelado.", YELLOW);
	else Status("Apagado: " + std::to_string(done) + (done == 1 ? " item." : " itens."));
}

void Manager::Rename()
{
	Panel& P = A();
	if (P.cur >= P.items.size() || P.items[P.cur].name == "..") return;
	Entry e = P.items[P.cur];
	if (Busy({e})) return;
	std::u32string v = fromOem(e.name);
	Draw();
	if (!PromptLine(scr, keys, "Novo nome: ", v) || v.empty()) return;
	std::string n = toOem(v);
	if (n == e.name) return;
	if (n.find_first_of("\\:*?\"<>|/") != std::string::npos) { Status("nome invalido (nao use \\ / : * ? \" < > |)", RED); return; }
	n = baseName(dsk_fix_name(join(P.path, n)));
	if (n == e.name) return;
	FRESULT r = f_rename(join(P.path, e.name).c_str(), join(P.path, n).c_str());
	sdcache_flush();
	if (r != FR_OK) { Status("Nao foi possivel renomear: " + fatErr(r), RED); return; }
	P.Load(n);
	if (B().path == P.path) B().Load();
	Status("Renomeado.");
}

void Manager::MkDir()
{
	std::u32string v;
	Draw();
	if (!PromptLine(scr, keys, "Nova pasta: ", v) || v.empty()) return;
	std::string n = toOem(v);
	std::string path = n[0] == '/' || !driveOf(n).empty() ? n : join(A().path, n);
	path = dsk_fix_name(path);
	FRESULT r = f_mkdir(path.c_str());
	sdcache_flush();
	if (r != FR_OK) { Status("Nao foi possivel criar a pasta: " + fatErr(r), RED); return; }
	A().Load(baseName(path));
	if (B().path == A().path) B().Load();
	Status("Pasta criada.");
}

void Manager::NewFile()
{
	std::u32string v;
	Draw();
	if (!PromptLine(scr, keys, "Novo arquivo (abre no editor): ", v) || v.empty()) return;
	std::string n = toOem(v);
	std::string path = dsk_fix_name(n[0] == '/' ? n : join(A().path, n));
	RunTextEditor(path);
	keys.Reset();
	A().Load(baseName(path));
}

void Manager::Info()
{
	Panel& P = A();
	if (P.cur >= P.items.size()) return;
	Entry e = P.items[P.cur];
	std::string path = e.name == ".." ? P.path : join(P.path, e.name);
	bool dir = e.dir;
	uint64_t bytes = e.size;
	unsigned files = 0, dirs = 0;
	if (dir) {
		scr.FillRow(scr.Rows() - 2, BLACK);
		scr.Text(1, scr.Rows() - 2, "somando o tamanho da pasta...", YELLOW, BLACK);
		std::vector<std::string> stack{path};
		bytes = 0;
		while (!stack.empty()) {
			std::string d = stack.back();
			stack.pop_back();
			DIR h;
			FILINFO fi;
			if (f_opendir(&h, d.c_str()) != FR_OK) continue;
			while (f_readdir(&h, &fi) == FR_OK && fi.fname[0]) {
				if (fi.fattrib & AM_DIR) { ++dirs; stack.push_back(join(d, fi.fname)); }
				else { ++files; bytes += fi.fsize; }
			}
			f_closedir(&h);
			idle();
		}
	}
	for (;;) {
		FILINFO fi{};
		bool have = e.name != ".." && f_stat(path.c_str(), &fi) == FR_OK;
		scr.Clear(BLACK);
		scr.FillRow(0, BLUE);
		scr.Text(0, 0, " Informacoes", WHITE, BLUE);
		unsigned r = 2;
		auto line = [&](const std::string& k, const std::string& v) {
			scr.Text(2, r, k, GRAY, BLACK);
			scr.Text(16, r, v, WHITE, BLACK);
			++r;
		};
		line("Nome:", showU(e.name == ".." ? baseName(P.path) : e.name));
		line("Local:", showPath(P.path));
		line("Tipo:", dir ? "pasta" : extOf(e.name).empty() ? "arquivo" : "arquivo ." + extOf(e.name));
		if (dir) {
			line("Conteudo:", std::to_string(files) + " arquivos em " + std::to_string(dirs) + " pastas");
			line("Tamanho:", fmtBytes(bytes) + " (" + std::to_string(bytes) + " bytes)");
		} else line("Tamanho:", fmtBytes(bytes) + " (" + std::to_string(bytes) + " bytes)");
		if (have) {
			line("Modificado:", fmtDate(fi.fdate, fi.ftime));
			std::string at;
			if (fi.fattrib & AM_RDO) at += "somente leitura  ";
			if (fi.fattrib & AM_HID) at += "oculto  ";
			if (fi.fattrib & AM_SYS) at += "sistema  ";
			if (fi.fattrib & AM_ARC) at += "arquivo  ";
			line("Atributos:", at.empty() ? "(nenhum)" : at);
			line("Nome curto:", fi.altname[0] ? std::string(fi.altname) : "-");
		}
		r++;
		line("Unidade:", (driveOf(P.path).empty() ? std::string("atual") : driveOf(P.path)) + "  " + FreeSpace(P.path));
		r++;
		if (have) scr.Text(2, r, "L liga/desliga somente leitura    O liga/desliga oculto    Esc volta", CYAN, BLACK);
		else scr.Text(2, r, "Esc volta", CYAN, BLACK);
		int sc;
		while ((sc = keys.Next()) < 0) idle();
		if (have && sc == letter('l')) { f_chmod(path.c_str(), (fi.fattrib & AM_RDO) ? 0 : AM_RDO, AM_RDO); sdcache_flush(); continue; }
		if (have && sc == letter('o')) { f_chmod(path.c_str(), (fi.fattrib & AM_HID) ? 0 : AM_HID, AM_HID); sdcache_flush(); continue; }
		break;
	}
	P.Load();
}

void Manager::SelectPattern(int mode)
{
	Panel& P = A();
	if (mode == 0) { for (auto& e : P.items) if (e.name != "..") e.marked = !e.marked; return; } // inverte
	std::u32string v = fromUtf8(lastPattern);
	Draw();
	if (!PromptLine(scr, keys, mode > 0 ? "Marcar (ex.: *.rom): " : "Desmarcar: ", v) || v.empty()) return;
	lastPattern = toUtf8(v);
	std::string pat = toOem(v);
	if (pat == "*.*") pat = "*";
	size_t n = 0;
	for (auto& e : P.items) {
		if (e.name == ".." || !wildMatch(pat.c_str(), e.name.c_str())) continue;
		if (e.marked != (mode > 0)) { e.marked = mode > 0; ++n; }
	}
	Status(std::to_string(n) + (mode > 0 ? " marcados." : " desmarcados."));
}

void Manager::SearchFiles()
{
	std::u32string v = fromUtf8("*");
	Draw();
	if (!PromptLine(scr, keys, "Buscar arquivos (* e ?) a partir de " + showU(A().path) + ": ", v) || v.empty()) return;
	std::string pat = toOem(v);
	if (pat.find_first_of("*?") == std::string::npos) pat = "*" + pat + "*";
	struct Hit { std::string dir, name; bool isDir; FSIZE_t size; };
	std::vector<Hit> hits;
	std::vector<std::string> stack{A().path};
	unsigned scanned = 0;
	bool stop = false;
	while (!stack.empty() && !stop && hits.size() < 2000) {
		std::string d = stack.back();
		stack.pop_back();
		DIR h;
		FILINFO fi;
		if (f_opendir(&h, d.c_str()) != FR_OK) continue;
		while (f_readdir(&h, &fi) == FR_OK && fi.fname[0]) {
			++scanned;
			bool isDir = fi.fattrib & AM_DIR;
			if (wildMatch(pat.c_str(), fi.fname)) hits.push_back({d, fi.fname, isDir, fi.fsize});
			if (isDir) stack.push_back(join(d, fi.fname));
		}
		f_closedir(&h);
		scr.FillRow(scr.Rows() - 2, BLACK);
		scr.Text(1, scr.Rows() - 2, "buscando... " + std::to_string(scanned) + " itens vistos, " + std::to_string(hits.size()) + " achados (Esc para)", YELLOW, BLACK);
		if (keys.Next() == K_ESC) stop = true;
		idle();
	}
	if (hits.empty()) { Status("Nada encontrado para \"" + toUtf8(v) + "\".", YELLOW); return; }
	size_t cur = 0, top = 0;
	for (;;) {
		unsigned rows = scr.Rows(), list = rows - 3;
		if (cur < top) top = cur;
		if (cur >= top + list) top = cur - list + 1;
		scr.Clear(BLACK);
		scr.FillRow(0, BLUE);
		scr.Text(0, 0, " Resultado da busca \"" + toUtf8(v) + "\": " + std::to_string(hits.size()) + " itens", WHITE, BLUE);
		for (unsigned r = 0; r < list && top + r < hits.size(); ++r) {
			const Hit& h = hits[top + r];
			bool s = top + r == cur;
			uint16_t bg = s ? CYAN : BLACK;
			scr.FillRow(1 + r, bg);
			std::u32string t = show(join(h.dir, h.name)) + (h.isDir ? U"/" : U"");
			scr.Text(1, 1 + r, t, s ? BLACK : (h.isDir ? WHITE : GRAY), bg);
			if (!h.isDir) { std::string sz = fmtSize(h.size); scr.Text(scr.Cols() - unsigned(sz.size()) - 1, 1 + r, sz, s ? BLACK : GRAY, bg); }
		}
		scr.FillRow(rows - 1, BLACK);
		scr.Text(0, rows - 1, "Enter vai ate o arquivo   F3 ver   Esc volta", CYAN, BLACK);
		int sc;
		while ((sc = keys.Next()) < 0) idle();
		if (sc == K_ESC || sc == K_F10) return;
		if (sc == K_UP && cur) --cur;
		else if (sc == K_DOWN && cur + 1 < hits.size()) ++cur;
		else if (sc == K_PGUP) cur = cur > list ? cur - list : 0;
		else if (sc == K_PGDN) cur = std::min(hits.size() - 1, cur + list);
		else if (sc == K_HOME) cur = 0;
		else if (sc == K_END) cur = hits.size() - 1;
		else if (sc == 0x3C && !hits[cur].isDir) Viewer(scr, keys).Run(join(hits[cur].dir, hits[cur].name));
		else if (sc == K_ENTER || sc == K_KPENTER) {
			A().path = hits[cur].dir;
			A().top = 0;
			A().Load(hits[cur].name);
			return;
		}
	}
}

void Manager::ChooseDrive()
{
	std::vector<std::string> drives;
	for (const char* d : {"SD:", "USB:", "USB2:", "USB3:"}) {
		FILINFO fi;
		DIR h;
		if (f_opendir(&h, (std::string(d) + "/").c_str()) == FR_OK) { f_closedir(&h); drives.push_back(d); }
		(void)fi;
	}
	std::string opts, keysAcc;
	for (size_t i = 0; i < drives.size(); ++i) {
		opts += std::to_string(i + 1) + " " + (drives[i] == "SD:" ? std::string("cartao SD") : "pendrive " + drives[i]) + "   ";
		keysAcc += char('1' + i);
	}
	Draw();
	char c = Ask(scr, keys, "Unidade: " + opts + "(Esc cancela)", keysAcc.c_str());
	if (!c) return;
	A().path = drives[size_t(c - '1')] + "/";
	A().cur = A().top = 0;
	A().Load("-");
}

void Manager::GoTo()
{
	std::u32string v = fromOem(A().path);
	Draw();
	if (!PromptLine(scr, keys, "Ir para a pasta: ", v) || v.empty()) return;
	std::string d = toOem(v);
	if (d[0] != '/' && driveOf(d).empty()) d = join(A().path, d);
	while (d.size() > 1 && d.back() == '/' && !isRoot(d)) d.pop_back();
	FILINFO fi;
	if (!isRoot(d) && (f_stat(d.c_str(), &fi) != FR_OK || !(fi.fattrib & AM_DIR))) { Status("Pasta nao encontrada: " + toUtf8(v), RED); return; }
	A().path = d;
	A().cur = A().top = 0;
	A().Load("-");
}

void Manager::Run(const std::string& start, MenuHost* h)
{
	host = h;
	if (!scr.Begin()) return;
	std::string s = start.empty() ? "/" : start;
	while (s.size() > 1 && s.back() == '/' && !isRoot(s)) s.pop_back();
	if (!started) {
		started = true;
		p[0].path = s;
		p[1].path = s == MSXPI_ROOT ? std::string(MSXPI_ROOT "/disks") : std::string(MSXPI_ROOT);
		FILINFO fi;
		if (f_stat(p[1].path.c_str(), &fi) != FR_OK) p[1].path = s;
	} else if (s != A().path && s != MSXPI_ROOT) {
		A().path = s; // aberto num lugar especifico (ex.: "edit pasta" no console)
		A().cur = A().top = 0;
	}
	ReloadBoth();
	keys.Reset();
	msg.clear();
	Loop();
	CloseImages(true);
	CloseZips(true);
	msxpi_input_flush();
}

void Manager::Loop()
{
	bool dirty = true;
	for (;;) {
		std::string oldMsg = msg;
		CloseImages(false);
		std::string was[2] = {p[0].path, p[1].path};
		if (!CloseZips(false)) { // Esc: volta para dentro do .zip
			for (int i = 0; i < ZIP_SLOTS; ++i) if (!zip_file(i).empty()) {
				bool shown = zip_index(p[0].path) == i || zip_index(p[1].path) == i;
				if (!shown) { A().path = zip_root(i); A().cur = A().top = 0; A().Load("-"); break; }
			}
			dirty = true;
		}
		if (p[0].path != was[0] || p[1].path != was[1] || msg != oldMsg) dirty = true;
		if (dirty) { Draw(); dirty = false; }
		int sc = keys.Next();
		if (sc < 0) {
			if (!typed.empty() && nowMs() - typedAt > 1500) { typed.clear(); dirty = true; }
			idle();
			continue;
		}
		dirty = true;
		msg.clear();
		Panel& P = A();
		unsigned listRows = scr.Rows() - 5;
		char32_t ch = keys.Char(sc);
		if (keys.ctrl) {
			switch (sc) {
			case letter('a'): for (auto& e : P.items) e.marked = e.name != ".."; continue;
			case letter('r'): ReloadBoth(); Status("Recarregado."); continue;
			case letter('h'): P.hidden = !P.hidden; P.Load(); Status(P.hidden ? "Mostrando arquivos ocultos." : "Escondendo arquivos ocultos."); continue;
			case letter('u'): std::swap(p[0], p[1]); continue;
			case letter('o'): B().path = P.path; B().cur = B().top = 0; B().Load("-"); continue;
			case letter('f'): SearchFiles(); continue;
			case letter('g'): GoTo(); continue;
			case letter('d'): ChooseDrive(); continue;
			case letter('q'): return;
			}
		}
		if (sc != K_BS && !(ch && ch != U' ' && ch != U'+' && ch != U'-' && ch != U'*')) typed.clear();
		switch (sc) {
		case K_ESC: case K_F10: return;
		case K_TAB: active = 1 - active; continue;
		case K_UP: if (P.cur) --P.cur; continue;
		case K_DOWN: if (P.cur + 1 < P.items.size()) ++P.cur; continue;
		case K_PGUP: P.cur = P.cur > listRows ? P.cur - listRows : 0; continue;
		case K_PGDN: P.cur = std::min(P.items.empty() ? 0 : P.items.size() - 1, P.cur + listRows); continue;
		case K_HOME: P.cur = 0; continue;
		case K_END: P.cur = P.items.empty() ? 0 : P.items.size() - 1; continue;
		case K_LEFT: P.cur = P.cur > listRows ? P.cur - listRows : 0; continue;
		case K_RIGHT: P.cur = std::min(P.items.empty() ? 0 : P.items.size() - 1, P.cur + listRows); continue;
		case K_ENTER: case K_KPENTER: Enter(); continue;
		case K_BS:
			if (!typed.empty()) { typed.pop_back(); continue; }
			Up();
			continue;
		case K_INS:
			if (P.cur < P.items.size() && P.items[P.cur].name != "..") P.items[P.cur].marked = !P.items[P.cur].marked;
			if (P.cur + 1 < P.items.size()) ++P.cur;
			continue;
		case K_F1: Help(); continue;
		case K_F2: Info(); continue;
		case 0x3C: // F3
			if (P.cur < P.items.size() && !P.items[P.cur].dir) Viewer(scr, keys).Run(join(P.path, P.items[P.cur].name));
			else if (P.cur < P.items.size()) Info();
			continue;
		case 0x3D: // F4 (Shift+F4: arquivo novo)
			if (keys.shift) { NewFile(); continue; }
			if (P.cur < P.items.size() && !P.items[P.cur].dir) {
				if (extOf(P.items[P.cur].name) == "zip") { OpenZip(join(P.path, P.items[P.cur].name)); continue; }
				if (isImageExt(extOf(P.items[P.cur].name)) && dsk_index(P.path) < 0) { OpenImage(join(P.path, P.items[P.cur].name)); continue; }
				RunTextEditor(join(P.path, P.items[P.cur].name));
				keys.Reset();
				P.Load();
			}
			continue;
		case 0x3E: if (keys.shift) MakeZip(); else CopyMove(false); continue; // F5 (Shift+F5: .zip)
		case 0x3F:                             // F6 (Shift+F6: renomear aqui)
			if (keys.shift) Rename(); else CopyMove(true);
			continue;
		case 0x40: MkDir(); continue;          // F7
		case 0x41: case K_DEL: Delete(); continue; // F8
		case 0x42:                             // F9
			P.sort = (P.sort + 1) % 4;
			P.Load();
			Status(std::string("Ordem: ") + kSortName[P.sort]);
			continue;
		}
		if (typed.empty()) {
			if (ch == U' ') {
				if (P.cur < P.items.size() && P.items[P.cur].name != "..") P.items[P.cur].marked = !P.items[P.cur].marked;
				if (P.cur + 1 < P.items.size()) ++P.cur;
				continue;
			}
			if (ch == U'+') { SelectPattern(1); continue; }
			if (ch == U'-') { SelectPattern(-1); continue; }
			if (ch == U'*') { SelectPattern(0); continue; }
		}
		// letras: pula para o nome que comeca com elas
		if (ch) {
			keys.dead = 0;
			uint64_t t = nowMs();
			if (t - typedAt > 1500) typed.clear();
			typedAt = t;
			typed += toOem(std::u32string(1, ch));
			std::string want = lower(typed);
			size_t startAt = typed.size() == 1 ? P.cur + 1 : P.cur;
			for (size_t k = 0; k < P.items.size(); ++k) {
				size_t i = (startAt + k) % P.items.size();
				if (lower(P.items[i].name).compare(0, want.size(), want) == 0) { P.cur = i; break; }
			}
		}
	}
}

Manager* g_Manager = nullptr;

} // namespace

void RunFileManager(const std::string& startDir, MenuHost* host)
{
	if (!g_Manager) g_Manager = new Manager; // lembra paineis e pastas entre aberturas
	g_Manager->Run(startDir, host);
}
