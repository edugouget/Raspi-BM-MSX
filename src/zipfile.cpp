// MSXPi - leitura e gravacao de .zip (ver zipfile.h)
#include "zipfile.h"
#include "config.h"
#include "sdcache.h"
#include "textscreen.h"

#include <fatfs/ff.h>
#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>

namespace {

constexpr uint32_t kMaxEntry = 256u << 20;   // maior arquivo aceito (vai para a RAM)

struct ZEntry {
	std::string raw;       // nome como esta no .zip
	std::string path;      // caminho relativo seguro para o FatFs (OEM)
	bool dir = false;
	uint16_t flags = 0, method = 0, time = 0, date = 0;
	uint32_t crc = 0, csize = 0, size = 0, offset = 0, attr = 0;
	uint16_t madeBy = 0;
};

struct Slot {
	std::string file;                  // .zip aberto
	std::vector<ZEntry> entries;
	std::string comment;
};
Slot g_Slots[ZIP_SLOTS];

struct File { // FIL com fechamento automatico
	FIL f;
	bool open = false;
	~File() { Close(); }
	FRESULT Open(const std::string& p, BYTE mode) { FRESULT r = f_open(&f, p.c_str(), mode); open = r == FR_OK; return r; }
	FRESULT Close() { if (!open) return FR_OK; open = false; return f_close(&f); }
	bool ReadAt(uint32_t off, void* p, size_t n)
	{
		UINT got = 0;
		return f_lseek(&f, off) == FR_OK && f_read(&f, p, UINT(n), &got) == FR_OK && got == n;
	}
	bool Write(const void* p, size_t n)
	{
		UINT put = 0;
		return !n || (f_write(&f, p, UINT(n), &put) == FR_OK && put == n);
	}
};

unsigned g16(const uint8_t* p) { return p[0] | (p[1] << 8); }
uint32_t g32(const uint8_t* p) { return g16(p) | (uint32_t(g16(p + 2)) << 16); }
void p16(std::string& s, unsigned v) { s += char(v); s += char(v >> 8); }
void p32(std::string& s, uint32_t v) { p16(s, v & 0xFFFF); p16(s, v >> 16); }

std::string low(const std::string& s)
{
	std::string o = s;
	for (auto& c : o) c = char(ff_wtoupper(ff_oem2uni((unsigned char)c, FF_CODE_PAGE)) < 0x80
		? tolower((unsigned char)c) : ff_uni2oem(ff_wtoupper(ff_oem2uni((unsigned char)c, FF_CODE_PAGE)), FF_CODE_PAGE));
	return o;
}

// Nome do .zip -> caminho relativo valido (sem "..", sem unidade, sem
// caracteres que o FAT recusa). "" = ignorar.
std::string safePath(const std::string& raw, bool utf8)
{
	std::string s = utf8 ? txt::toOem(txt::fromUtf8(raw)) : raw, out;
	std::replace(s.begin(), s.end(), '\\', '/');
	size_t i = 0;
	while (i <= s.size()) {
		size_t j = s.find('/', i);
		if (j == std::string::npos) j = s.size();
		std::string seg = s.substr(i, j - i);
		i = j + 1;
		for (auto& c : seg) if ((unsigned char)c < 32 || strchr("\"*:<>?|", c)) c = '_';
		while (!seg.empty() && (seg.back() == ' ' || seg.back() == '.')) seg.pop_back(); // tira "." e ".."
		if (seg.empty()) continue;
		if (seg.size() > 200) seg = seg.substr(0, 190) + seg.substr(seg.size() - 8);
		if (!out.empty()) out += '/';
		out += seg;
	}
	return out;
}

bool readDirectory(const std::string& file, std::vector<ZEntry>& v, std::string* comment, std::string& err)
{
	File f;
	if (f.Open(file, FA_READ) != FR_OK) { err = "nao foi possivel abrir o arquivo"; return false; }
	uint32_t size = uint32_t(f_size(&f.f));
	uint32_t tail = std::min<uint32_t>(size, 65557);
	std::vector<uint8_t> b(tail);
	if (tail < 22 || !f.ReadAt(size - tail, b.data(), tail)) { err = "nao e um .zip"; return false; }
	long e = long(tail) - 22;
	while (e >= 0 && g32(&b[size_t(e)]) != 0x06054b50) --e;
	if (e < 0) { err = "nao e um .zip (ou esta incompleto)"; return false; }
	const uint8_t* p = &b[size_t(e)];
	unsigned n = g16(p + 10);
	uint32_t cdSize = g32(p + 12), cdOff = g32(p + 16);
	if (g16(p + 4) || n == 0xFFFF || cdOff == 0xFFFFFFFF) { err = "tipo de .zip nao suportado (dividido ou zip64)"; return false; }
	if (comment) comment->assign(reinterpret_cast<const char*>(p) + 22, std::min<size_t>(g16(p + 20), tail - size_t(e) - 22));
	// lixo antes do .zip (ex.: auto-extraivel) desloca tudo
	uint32_t end = size - tail + uint32_t(e);
	if (uint64_t(cdOff) + cdSize > end) { err = ".zip danificado"; return false; }
	uint32_t shift = end - cdSize - cdOff;
	std::vector<uint8_t> cd(cdSize);
	if (cdSize && !f.ReadAt(cdOff + shift, cd.data(), cdSize)) { err = "erro de leitura"; return false; }
	size_t q = 0;
	std::map<std::string, int> used;
	for (unsigned i = 0; i < n; ++i) {
		if (q + 46 > cd.size() || g32(&cd[q]) != 0x02014b50) { err = ".zip danificado"; return false; }
		const uint8_t* h = &cd[q];
		ZEntry z;
		unsigned nl = g16(h + 28), xl = g16(h + 30), cl = g16(h + 32);
		if (q + 46 + nl + xl + cl > cd.size()) { err = ".zip danificado"; return false; }
		z.madeBy = uint16_t(g16(h + 4));
		z.flags = uint16_t(g16(h + 8)); z.method = uint16_t(g16(h + 10));
		z.time = uint16_t(g16(h + 12)); z.date = uint16_t(g16(h + 14));
		z.crc = g32(h + 16); z.csize = g32(h + 20); z.size = g32(h + 24);
		z.attr = g32(h + 38); z.offset = g32(h + 42) + shift;
		z.raw.assign(reinterpret_cast<const char*>(h) + 46, nl);
		z.dir = !z.raw.empty() && (z.raw.back() == '/' || z.raw.back() == '\\');
		bool utf8 = (z.flags & 0x800) != 0;
		if (!utf8) { // o zip do Linux grava UTF-8 sem avisar
			bool high = false;
			for (unsigned char c : z.raw) if (c >= 0x80) high = true;
			if (high) txt::fromUtf8(z.raw, &utf8);
		}
		z.path = safePath(z.raw, utf8);
		q += 46 + nl + xl + cl;
		if (z.path.empty()) continue;
		if (!z.dir && used.count(low(z.path))) { // nomes que o FAT considera iguais
			size_t d = z.path.rfind('.'), s = z.path.rfind('/');
			if (d == std::string::npos || (s != std::string::npos && d < s)) d = z.path.size();
			std::string t;
			int k = 1;
			do t = z.path.substr(0, d) + "~" + std::to_string(k++) + z.path.substr(d); while (used.count(low(t)));
			z.path = t;
		}
		used[low(z.path)] = 1;
		if (!z.dir) {
			if (z.flags & 1) { err = "o .zip tem senha"; return false; }
			if (z.method != 0 && z.method != 8) { err = "metodo de compactacao " + std::to_string(z.method) + " nao suportado"; return false; }
			if (z.size > kMaxEntry || z.csize > kMaxEntry) { err = "arquivo grande demais dentro do .zip"; return false; }
		}
		v.push_back(std::move(z));
	}
	return true;
}

// cria as pastas de 'rel' dentro de 'base' (last = inclui o ultimo nome)
void makeDirs(const std::string& base, const std::string& rel, bool last)
{
	size_t i = 0;
	while ((i = rel.find('/', i)) != std::string::npos) { f_mkdir((base + "/" + rel.substr(0, i)).c_str()); ++i; }
	if (last) f_mkdir((base + "/" + rel).c_str());
}

// le os dados compactados de uma entrada
bool readData(File& f, const ZEntry& z, std::vector<uint8_t>& c)
{
	uint8_t h[30];
	if (!f.ReadAt(z.offset, h, 30) || g32(h) != 0x04034b50) return false;
	uint32_t at = z.offset + 30 + g16(h + 26) + g16(h + 28);
	if (uint64_t(at) + z.csize > f_size(&f.f)) return false;
	c.resize(z.csize);
	return c.empty() || f.ReadAt(at, c.data(), c.size());
}

void setTime(const std::string& p, uint16_t date, uint16_t time)
{
	FILINFO fi{};
	fi.fdate = date; fi.ftime = time;
	if (date) f_utime(p.c_str(), &fi);
}

bool extractAll(const std::string& file, const std::vector<ZEntry>& v, const std::string& base, unsigned& count,
                std::string& err, const ZipPoll& poll)
{
	uint64_t total = 0, done = 0;
	for (auto& z : v) total += z.size;
	DWORD fc;
	FATFS* fs;
	size_t colon = base.find(':');
	if (f_getfree(colon == std::string::npos ? "" : base.substr(0, colon + 1).c_str(), &fc, &fs) == FR_OK &&
	    uint64_t(fc) * fs->csize * 512 < total + (uint64_t(v.size()) + 8) * fs->csize * 256) {
		err = "nao ha espaco livre para extrair";
		return false;
	}
	File in;
	if (in.Open(file, FA_READ) != FR_OK) { err = "nao foi possivel abrir o arquivo"; return false; }
	std::vector<uint8_t> c, out(65536);
	count = 0;
	for (auto& z : v) {
		std::string name = z.path.substr(z.path.rfind('/') + 1);
		if (!poll(done, total, z.path)) { err = "cancelado"; return false; }
		makeDirs(base, z.path, z.dir);
		if (z.dir) continue;
		std::string path = base + "/" + z.path;
		if (!readData(in, z, c)) { err = ".zip danificado: " + name; return false; }
		f_chmod(path.c_str(), 0, AM_RDO);
		File o;
		FRESULT r = o.Open(path, FA_WRITE | FA_CREATE_ALWAYS);
		if (r != FR_OK) { err = "nao foi possivel criar " + name + " (FatFs " + std::to_string(int(r)) + ")"; return false; }
		uint32_t crc = crc32(0, nullptr, 0), len = 0;
		bool ok = true, disk = true, stop = false;
		auto put = [&](const uint8_t* p, size_t n) {
			crc = uint32_t(crc32(crc, p, uInt(n)));
			len += uint32_t(n);
			done += n;
			disk = o.Write(p, n);
			if (!poll(done, total, z.path)) stop = true;
			return disk && !stop;
		};
		if (z.method == 0) {
			for (size_t i = 0; ok && i < c.size(); i += 65536) ok = put(&c[i], std::min<size_t>(65536, c.size() - i));
		} else {
			z_stream s{};
			inflateInit2(&s, -MAX_WBITS);
			s.next_in = c.data();
			s.avail_in = uInt(c.size());
			int zr = Z_OK;
			while (ok && zr != Z_STREAM_END) {
				s.next_out = out.data();
				s.avail_out = uInt(out.size());
				zr = inflate(&s, Z_NO_FLUSH);
				if (zr != Z_OK && zr != Z_STREAM_END) { ok = false; break; }
				if (!put(out.data(), out.size() - s.avail_out)) ok = false;
			}
			inflateEnd(&s);
		}
		if (o.Close() != FR_OK) disk = false;
		if (stop) { err = "cancelado"; f_unlink(path.c_str()); return false; }
		if (!disk) { err = "erro de gravacao (cartao cheio?)"; f_unlink(path.c_str()); return false; }
		if (!ok || crc != z.crc || len != z.size) { err = ".zip danificado: " + name; f_unlink(path.c_str()); return false; }
		setTime(path, z.date, z.time);
		++count;
	}
	return true;
}

bool removeTree(const std::string& p)
{
	for (;;) { // apaga em lotes: apagar durante a leitura da pasta nao e seguro
		std::vector<std::pair<std::string, bool>> v;
		DIR d;
		FILINFO fi;
		if (f_opendir(&d, p.c_str()) != FR_OK) return true; // nao existe
		while (v.size() < 200 && f_readdir(&d, &fi) == FR_OK && fi.fname[0]) v.push_back({fi.fname, (fi.fattrib & AM_DIR) != 0});
		f_closedir(&d);
		if (v.empty()) break;
		for (auto& [n, dir] : v) {
			std::string q = p + "/" + n;
			f_chmod(q.c_str(), 0, AM_RDO);
			if (dir ? !removeTree(q) : f_unlink(q.c_str()) != FR_OK) return false;
		}
	}
	return f_unlink(p.c_str()) == FR_OK;
}

// ---------------------------------------------------------------- compactador
// DEFLATE: LZ77 com cadeias de hash e codigos de Huffman fixos.
class Deflater
{
public:
	std::vector<uint8_t> out;
	void Run(const std::vector<uint8_t>& in)
	{
		out.clear();
		out.reserve(in.size() / 2 + 64);
		size_t n = in.size();
		head.assign(1u << 15, -1);
		prev.assign(32768, -1);
		Bits(1, 1); Bits(1, 2); // bloco final, Huffman fixo
		size_t i = 0;
		while (i < n) {
			unsigned dist = 0, len = Find(in, i, dist);
			if (len >= 3 && len < 64 && i + 1 < n) { // vale esperar um byte por uma repeticao maior?
				unsigned d2 = 0;
				Insert(in, i);
				unsigned l2 = Find(in, i + 1, d2);
				if (l2 > len) { Literal(in[i]); ++i; len = l2; dist = d2; }
				else { Match(len, dist); for (size_t k = 1; k < len; ++k) Insert(in, i + k); i += len; continue; }
			}
			if (len >= 3) { Match(len, dist); for (size_t k = 0; k < len; ++k) Insert(in, i + k); i += len; }
			else { Literal(in[i]); Insert(in, i); ++i; }
		}
		Literal(256);
		if (cnt) { out.push_back(uint8_t(acc)); acc = 0; cnt = 0; }
	}

private:
	uint32_t acc = 0;
	unsigned cnt = 0;
	std::vector<int32_t> head, prev;

	void Bits(uint32_t v, unsigned n)
	{
		acc |= v << cnt;
		cnt += n;
		while (cnt >= 8) { out.push_back(uint8_t(acc)); acc >>= 8; cnt -= 8; }
	}
	void Code(uint32_t v, unsigned n) // Huffman vai do bit mais alto para o mais baixo
	{
		uint32_t r = 0;
		for (unsigned k = 0; k < n; ++k) r |= ((v >> k) & 1) << (n - 1 - k);
		Bits(r, n);
	}
	void Literal(unsigned c)
	{
		if (c < 144) Code(0x30 + c, 8);
		else if (c < 256) Code(0x190 + c - 144, 9);
		else if (c < 280) Code(c - 256, 7);
		else Code(0xC0 + c - 280, 8);
	}
	void Match(unsigned len, unsigned dist)
	{
		static const uint16_t lb[] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
		static const uint8_t le[] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
		static const uint16_t db[] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
		static const uint8_t de[] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
		int k = 28;
		while (lb[k] > len) --k;
		Literal(unsigned(257 + k));
		Bits(len - lb[k], le[k]);
		k = 29;
		while (db[k] > dist) --k;
		Code(unsigned(k), 5);
		Bits(dist - db[k], de[k]);
	}
	static unsigned Hash(const uint8_t* p) { return ((p[0] | (p[1] << 8) | (uint32_t(p[2]) << 16)) * 2654435761u) >> 17; }
	void Insert(const std::vector<uint8_t>& in, size_t i)
	{
		if (i + 3 > in.size()) return;
		unsigned h = Hash(&in[i]);
		prev[i & 32767] = head[h];
		head[h] = int32_t(i);
	}
	unsigned Find(const std::vector<uint8_t>& in, size_t i, unsigned& dist)
	{
		if (i + 3 > in.size()) return 0;
		unsigned best = 2, max = unsigned(std::min<size_t>(258, in.size() - i));
		const uint8_t* a = &in[i];
		int32_t p = head[Hash(a)];
		for (int chain = 64; p >= 0 && i - size_t(p) <= 32768 - 300 && chain; --chain) {
			const uint8_t* b = &in[size_t(p)];
			if (size_t(p) < i && b[best] == a[best] && b[0] == a[0]) {
				unsigned l = 0;
				while (l < max && a[l] == b[l]) ++l;
				if (l > best) { best = l; dist = unsigned(i - size_t(p)); if (l == max) break; }
			}
			int32_t q = prev[size_t(p) & 32767];
			if (q >= p) break;
			p = q;
		}
		return best >= 3 ? best : 0;
	}
};

struct Source { std::string rel; bool dir; uint32_t size; uint16_t date, time; };

void walk(const std::string& base, const std::string& rel, std::vector<Source>& v)
{
	std::vector<Source> here;
	{
		DIR d;
		auto fi = std::make_unique<FILINFO>();
		if (f_opendir(&d, (base + (rel.empty() ? "" : "/" + rel)).c_str()) != FR_OK) return;
		while (f_readdir(&d, fi.get()) == FR_OK && fi->fname[0])
			here.push_back({(rel.empty() ? "" : rel + "/") + fi->fname, (fi->fattrib & AM_DIR) != 0, uint32_t(fi->fsize), fi->fdate, fi->ftime});
		f_closedir(&d);
	}
	for (auto& s : here) { v.push_back(s); if (s.dir) walk(base, s.rel, v); }
}

bool readFile(const std::string& p, std::vector<uint8_t>& b)
{
	File f;
	if (f.Open(p, FA_READ) != FR_OK || f_size(&f.f) > kMaxEntry) return false;
	b.resize(size_t(f_size(&f.f)));
	return b.empty() || f.ReadAt(0, b.data(), b.size());
}

uint32_t crcOf(const std::vector<uint8_t>& b) { return uint32_t(crc32(crc32(0, nullptr, 0), b.data(), uInt(b.size()))); }

// Grava 'file' com 'src' (relativos a base). O que for igual a uma entrada de
// 'old' (no .zip oldFile) e copiado sem recompactar.
bool writeZip(const std::string& file, const std::string& base, const std::vector<Source>& src,
              const std::vector<ZEntry>& old, const std::string& oldFile, const std::string& comment,
              unsigned& count, std::string& err, const ZipPoll& poll)
{
	std::string tmp = file.substr(0, file.rfind('/') + 1) + "MSXPI$$$.TMP";
	std::map<std::string, const ZEntry*> by;
	for (auto& z : old) by[low(z.path)] = &z;
	uint64_t total = 0, done = 0;
	for (auto& s : src) total += s.size;
	if (src.size() > 65000) { err = "arquivos demais"; return false; }
	File in, out;
	if (!oldFile.empty() && in.Open(oldFile, FA_READ) != FR_OK) { err = "nao foi possivel reler o .zip"; return false; }
	if (out.Open(tmp, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) { err = "nao foi possivel criar o arquivo"; return false; }
	std::string cd;
	uint32_t pos = 0;
	unsigned n = 0;
	count = 0;
	auto df = std::make_unique<Deflater>();
	std::vector<uint8_t> data, packed;
	auto fail = [&](const std::string& e) { err = e; out.Close(); f_unlink(tmp.c_str()); return false; };
	for (auto& s : src) {
		if (!poll(done, total, s.rel)) return fail("cancelado");
		ZEntry z;
		auto it = by.find(low(s.rel));
		const ZEntry* o = it == by.end() || it->second->dir != s.dir ? nullptr : it->second;
		const std::vector<uint8_t>* body = nullptr;
		if (s.dir) {
			data.clear();
			body = &data;
		} else {
			if (!readFile(base + "/" + s.rel, data)) return fail("erro ao ler " + s.rel.substr(s.rel.rfind('/') + 1));
			z.crc = crcOf(data);
			z.size = uint32_t(data.size());
			if (o && o->crc == z.crc && o->size == z.size) {
				if (!readData(in, *o, packed)) return fail("erro ao reler o .zip");
				z.method = o->method;
				body = &packed;
			} else {
				o = nullptr;
				df->Run(data);
				if (df->out.size() < data.size()) { z.method = 8; body = &df->out; } else body = &data;
			}
			++count;
		}
		if (o) { z.raw = o->raw; z.flags = o->flags & 0x0806; z.date = o->date; z.time = o->time; z.attr = o->attr; z.madeBy = o->madeBy; }
		else {
			z.raw = txt::toUtf8(txt::fromOem(s.rel)) + (s.dir ? "/" : "");
			for (unsigned char c : z.raw) if (c >= 0x80) z.flags = 0x800;
			z.date = s.date ? s.date : 0x21; z.time = s.time; // sem relogio: 01/01/1980
			z.attr = s.dir ? 0x10 : 0x20;
			z.madeBy = 20;
		}
		z.csize = uint32_t(body->size());
		std::string mid;
		p16(mid, 20); p16(mid, z.flags); p16(mid, z.method); p16(mid, z.time); p16(mid, z.date);
		p32(mid, z.crc); p32(mid, z.csize); p32(mid, z.size); p16(mid, unsigned(z.raw.size())); p16(mid, 0);
		std::string h;
		p32(h, 0x04034b50);
		h += mid + z.raw;
		p32(cd, 0x02014b50);
		p16(cd, z.madeBy);
		cd += mid;
		p16(cd, 0); p16(cd, 0); p16(cd, 0); p32(cd, z.attr); p32(cd, pos);
		cd += z.raw;
		if (uint64_t(pos) + h.size() + body->size() > 0xF0000000u) return fail("o .zip ficaria grande demais");
		if (!out.Write(h.data(), h.size()) || !out.Write(body->data(), body->size())) return fail("erro de gravacao (cartao cheio?)");
		pos += uint32_t(h.size() + body->size());
		done += s.size;
		++n;
	}
	uint32_t cdSize = uint32_t(cd.size());
	p32(cd, 0x06054b50);
	p16(cd, 0); p16(cd, 0); p16(cd, n); p16(cd, n); p32(cd, cdSize); p32(cd, pos);
	p16(cd, unsigned(comment.size()));
	cd += comment;
	if (!out.Write(cd.data(), cd.size()) || out.Close() != FR_OK) return fail("erro de gravacao (cartao cheio?)");
	in.Close();
	f_chmod(file.c_str(), 0, AM_RDO);
	FRESULT r = f_unlink(file.c_str());
	if (r == FR_OK || r == FR_NO_FILE) r = f_rename(tmp.c_str(), file.c_str());
	sdcache_flush();
	if (r != FR_OK) { err = "nao foi possivel trocar o arquivo (novo em " + tmp + ")"; return false; }
	return true;
}

bool sameOrInside(const std::string& path, const std::string& of)
{
	std::string a = low(path), b = low(of);
	if (a.compare(0, 3, "sd:") == 0) a.erase(0, 3);
	if (b.compare(0, 3, "sd:") == 0) b.erase(0, 3);
	return a.compare(0, b.size(), b) == 0 && (a.size() == b.size() || a[b.size()] == '/' || b.back() == '/');
}

} // namespace

std::string zip_root(int slot) { return std::string(MSXPI_USER "/zip") + std::to_string(slot + 1); }
const std::string& zip_file(int slot) { return g_Slots[slot].file; }

int zip_index(const std::string& path)
{
	for (int i = 0; i < ZIP_SLOTS; ++i) if (!g_Slots[i].file.empty() && sameOrInside(path, zip_root(i))) return i;
	return -1;
}

bool zip_in_use(const std::string& path)
{
	for (int i = 0; i < ZIP_SLOTS; ++i)
		if (!g_Slots[i].file.empty() && (sameOrInside(g_Slots[i].file, path) || sameOrInside(zip_root(i), path))) return true;
	return false;
}

int zip_mount(const std::string& file, std::string& err, const ZipPoll& poll)
{
	int s = 0;
	while (s < ZIP_SLOTS && !g_Slots[s].file.empty()) ++s;
	if (s == ZIP_SLOTS) { err = "ha .zip demais abertos"; return -1; }
	Slot n;
	if (!readDirectory(file, n.entries, &n.comment, err)) return -1;
	std::string root = zip_root(s);
	f_mkdir(MSXPI_USER);
	if (!removeTree(root)) { err = "nao foi possivel limpar " + root; return -1; } // sobra de um desligamento
	FRESULT r = f_mkdir(root.c_str());
	if (r != FR_OK) { err = "nao foi possivel criar " + root; return -1; }
	unsigned count;
	if (!extractAll(file, n.entries, root, count, err, poll)) { removeTree(root); sdcache_flush(); return -1; }
	sdcache_flush();
	n.file = file;
	g_Slots[s] = std::move(n);
	return s;
}

bool zip_changed(int slot)
{
	Slot& z = g_Slots[slot];
	std::vector<Source> v;
	walk(zip_root(slot), "", v);
	std::map<std::string, const ZEntry*> by;
	std::map<std::string, bool> implied; // pastas sem entrada propria no .zip
	for (auto& e : z.entries) {
		by[low(e.path)] = &e;
		for (size_t i = 0; (i = e.path.find('/', i)) != std::string::npos; ++i) implied[low(e.path.substr(0, i))] = true;
	}
	std::vector<uint8_t> b;
	std::map<std::string, bool> have;
	for (auto& s : v) {
		std::string k = low(s.rel);
		have[k] = true;
		auto it = by.find(k);
		if (it == by.end()) { if (s.dir && implied.count(k)) continue; return true; }
		const ZEntry& e = *it->second;
		if (e.dir != s.dir) return true;
		if (s.dir) continue;
		if (e.path.substr(e.path.rfind('/') + 1) != s.rel.substr(s.rel.rfind('/') + 1)) return true; // so maiusculas
		if (e.size != s.size) return true;
		if ((!e.date || e.date != s.date || e.time != s.time) && (!readFile(zip_root(slot) + "/" + s.rel, b) || crcOf(b) != e.crc)) return true;
	}
	for (auto& [k, e] : by) if (!have.count(k)) return true;
	return false;
}

bool zip_save(int slot, std::string& err, const ZipPoll& poll)
{
	Slot& z = g_Slots[slot];
	std::vector<Source> v;
	walk(zip_root(slot), "", v);
	unsigned count;
	// entradas com o nome mudado so em maiusculas precisam do nome novo
	std::vector<ZEntry> old = z.entries;
	for (auto& s : v) for (auto& e : old)
		if (e.path != s.rel && low(e.path) == low(s.rel)) { e.path.clear(); }
	old.erase(std::remove_if(old.begin(), old.end(), [](const ZEntry& e) { return e.path.empty(); }), old.end());
	return writeZip(z.file, zip_root(slot), v, old, z.file, z.comment, count, err, poll);
}

std::string zip_unmount(int slot, bool keep)
{
	std::string root = zip_root(slot), to;
	g_Slots[slot] = Slot();
	if (keep) {
		for (int i = 1; i < 100; ++i) {
			to = MSXPI_USER "/zip-recuperado-" + std::to_string(i);
			FRESULT r = f_rename(root.c_str(), to.c_str());
			if (r == FR_OK) break;
			if (r != FR_EXIST) { to = root; break; }
		}
	} else removeTree(root);
	sdcache_flush();
	return to;
}

bool zip_extract(const std::string& file, const std::string& dest, unsigned& count, std::string& err, const ZipPoll& poll)
{
	std::vector<ZEntry> v;
	if (!readDirectory(file, v, nullptr, err)) return false;
	std::string base = dest;
	while (!base.empty() && base.back() == '/') base.pop_back();
	FILINFO fi;
	if (!base.empty() && base.back() != ':' && (f_stat(base.c_str(), &fi) != FR_OK)) {
		size_t from = base.find(':') == std::string::npos ? 0 : base.find(':') + 1;
		for (size_t i = from + 1; (i = base.find('/', i)) != std::string::npos; ++i) f_mkdir(base.substr(0, i).c_str());
		FRESULT r = f_mkdir(base.c_str());
		if (r != FR_OK) { err = "nao foi possivel criar a pasta (FatFs " + std::to_string(int(r)) + ")"; return false; }
	}
	bool ok = extractAll(file, v, base, count, err, poll);
	sdcache_flush();
	return ok;
}

bool zip_create(const std::string& file, const std::string& dir, const std::vector<std::string>& names,
                unsigned& count, std::string& err, const ZipPoll& poll)
{
	std::string base = dir;
	while (!base.empty() && base.back() == '/') base.pop_back();
	std::vector<Source> v;
	for (auto& n : names) {
		FILINFO fi;
		if (f_stat((base + "/" + n).c_str(), &fi) != FR_OK) { err = "nao encontrado: " + n; return false; }
		v.push_back({n, (fi.fattrib & AM_DIR) != 0, uint32_t(fi.fsize), fi.fdate, fi.ftime});
		if (fi.fattrib & AM_DIR) walk(base, n, v);
	}
	// o proprio .zip (se ficar dentro da pasta compactada) nao entra
	v.erase(std::remove_if(v.begin(), v.end(), [&](const Source& s) { return sameOrInside(base + "/" + s.rel, file); }), v.end());
	return writeZip(file, base, v, {}, "", "", count, err, poll);
}
