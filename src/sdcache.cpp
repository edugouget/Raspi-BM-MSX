// MSXPi - cache de setores do cartao SD/pendrive (ver sdcache.h)
#include "sdcache.h"

#include <circle/device.h>
#include <circle/timer.h>
#include <circle/types.h>
#include <circle/util.h>
#include <cstdio>
#include <cstdint>
#include <unordered_map>
#include <vector>
#include <algorithm>

// ganchos definidos no diskio.cpp do FatFs (Circle); devolvem DRESULT (0 = ok)
extern "C" {
extern int (*fatfs_cache_read)(unsigned char pdrv, CDevice* dev, unsigned char* buf, unsigned long long sector, unsigned count);
extern int (*fatfs_cache_write)(unsigned char pdrv, CDevice* dev, const unsigned char* buf, unsigned long long sector, unsigned count);
extern int (*fatfs_cache_sync)(unsigned char pdrv);
}

namespace {

constexpr unsigned SS = 512;            // setor
constexpr unsigned CHUNK = 32;          // setores por bloco do cache (16 KB)
constexpr unsigned NCHUNKS = 512;       // 8 MB de cache
constexpr unsigned BIG = 2 * CHUNK;     // acessos deste tamanho vao direto ao cartao
constexpr uint64_t IDLE_US = 500000;    // grava 0,5 s apos a ultima gravacao...
constexpr uint64_t MAXAGE_US = 2000000; // ...ou no maximo 2 s apos a primeira pendente

enum { R_OK = 0, R_ERROR = 1 };

struct Entry {
	uint64_t key = ~0ull;      // (pdrv << 56) | numero do bloco
	CDevice* dev = nullptr;
	unsigned valid = 0;        // setores validos (bloco final do volume pode ser menor)
	int dirtyLo = -1, dirtyHi = -1;
	int prev = -1, next = -1;  // lista LRU
	alignas(64) uint8_t data[CHUNK * SS];
};

struct Stats {
	uint64_t fsReadCalls, fsReadSect, fsWriteCalls, fsWriteSect;
	uint64_t devReadCmds, devReadSect, devWriteCmds, devWriteSect;
	uint64_t devReadUs, devWriteUs;
	uint64_t hits, misses, flushes;
};

bool g_on = true;
Entry* g_ent = nullptr;
std::unordered_map<uint64_t, int> g_map;
int g_head = -1, g_tail = -1;     // head = mais recente
std::vector<int> g_free;
unsigned g_dirty = 0;
uint64_t g_lastWrite = 0, g_firstDirty = 0;
bool g_busy = false;
Stats g_st{};

uint64_t now() { return CTimer::GetClockTicks64(); }

uint8_t* alignedTmp(size_t n)
{
	static std::vector<uint8_t> buf;
	if (buf.size() < n + 64) buf.resize(n + 64);
	auto p = reinterpret_cast<uintptr_t>(buf.data());
	return reinterpret_cast<uint8_t*>((p + 63) & ~uintptr_t(63));
}

uint64_t devSectors(CDevice* dev)
{
	u64 s = dev->GetSize();
	return s == (u64)-1 ? ~0ull : s / SS;
}

// operacoes diretas no dispositivo (buffer alinhado em 4)
bool devRead(CDevice* dev, uint8_t* buf, uint64_t sector, unsigned count)
{
	uint64_t t = now();
	dev->Seek(sector * SS);
	bool ok = dev->Read(buf, count * SS) >= 0;
	g_st.devReadUs += now() - t;
	++g_st.devReadCmds; g_st.devReadSect += count;
	return ok;
}
bool devWrite(CDevice* dev, const uint8_t* buf, uint64_t sector, unsigned count)
{
	uint64_t t = now();
	dev->Seek(sector * SS);
	bool ok = dev->Write(buf, count * SS) >= 0;
	g_st.devWriteUs += now() - t;
	++g_st.devWriteCmds; g_st.devWriteSect += count;
	return ok;
}
bool devReadAny(CDevice* dev, uint8_t* buf, uint64_t sector, unsigned count)
{
	if ((reinterpret_cast<uintptr_t>(buf) & 3) == 0) return devRead(dev, buf, sector, count);
	uint8_t* t = alignedTmp(size_t(count) * SS);
	if (!devRead(dev, t, sector, count)) return false;
	memcpy(buf, t, size_t(count) * SS);
	return true;
}
bool devWriteAny(CDevice* dev, const uint8_t* buf, uint64_t sector, unsigned count)
{
	if ((reinterpret_cast<uintptr_t>(buf) & 3) == 0) return devWrite(dev, buf, sector, count);
	uint8_t* t = alignedTmp(size_t(count) * SS);
	memcpy(t, buf, size_t(count) * SS);
	return devWrite(dev, t, sector, count);
}

void unlink(int i)
{
	Entry& e = g_ent[i];
	if (e.prev >= 0) g_ent[e.prev].next = e.next; else g_head = e.next;
	if (e.next >= 0) g_ent[e.next].prev = e.prev; else g_tail = e.prev;
	e.prev = e.next = -1;
}
void pushFront(int i)
{
	Entry& e = g_ent[i];
	e.prev = -1; e.next = g_head;
	if (g_head >= 0) g_ent[g_head].prev = i;
	g_head = i;
	if (g_tail < 0) g_tail = i;
}

bool flushEntry(Entry& e)
{
	if (e.dirtyLo < 0) return true;
	uint64_t first = (e.key & ((1ull << 56) - 1)) * CHUNK;
	bool ok = devWrite(e.dev, e.data + e.dirtyLo * SS, first + e.dirtyLo, unsigned(e.dirtyHi - e.dirtyLo + 1));
	e.dirtyLo = e.dirtyHi = -1;
	--g_dirty;
	++g_st.flushes;
	return ok;
}

bool flushAll(int pdrv)
{
	if (!g_dirty) return true;
	// grava em ordem de setor: o cartao prefere gravacoes sequenciais
	std::vector<int> v;
	for (unsigned i = 0; i < NCHUNKS; ++i)
		if (g_ent[i].dirtyLo >= 0 && (pdrv < 0 || int(g_ent[i].key >> 56) == pdrv)) v.push_back(int(i));
	std::sort(v.begin(), v.end(), [](int a, int b) { return g_ent[a].key < g_ent[b].key; });
	bool ok = true;
	for (int i : v) ok = flushEntry(g_ent[i]) && ok;
	return ok;
}

// devolve o bloco (carregado do cartao se preciso); load=false: sera todo sobrescrito
Entry* getChunk(unsigned char pdrv, CDevice* dev, uint64_t chunk, bool load, bool& ok)
{
	ok = true;
	uint64_t key = (uint64_t(pdrv) << 56) | chunk;
	auto it = g_map.find(key);
	if (it != g_map.end()) {
		++g_st.hits;
		unlink(it->second); pushFront(it->second);
		return &g_ent[it->second];
	}
	++g_st.misses;
	int i;
	if (!g_free.empty()) { i = g_free.back(); g_free.pop_back(); }
	else {
		i = g_tail;
		Entry& old = g_ent[i];
		if (old.dirtyLo >= 0 && !flushEntry(old)) ok = false;
		g_map.erase(old.key);
		unlink(i);
	}
	Entry& e = g_ent[i];
	e.key = key; e.dev = dev; e.dirtyLo = e.dirtyHi = -1;
	uint64_t total = devSectors(dev), first = chunk * CHUNK;
	e.valid = total > first ? unsigned(std::min<uint64_t>(CHUNK, total - first)) : 0;
	if (load && e.valid && !devRead(dev, e.data, first, e.valid)) {
		ok = false;
		e.key = ~0ull;
		g_free.push_back(i);
		return nullptr;
	}
	g_map[key] = i;
	pushFront(i);
	return &e;
}

int cacheRead(unsigned char pdrv, CDevice* dev, unsigned char* buf, unsigned long long sector, unsigned count)
{
	++g_st.fsReadCalls; g_st.fsReadSect += count;
	if (!g_on || g_busy) return devReadAny(dev, buf, sector, count) ? R_OK : R_ERROR;
	g_busy = true;
	int rc = R_OK;
	if (count >= BIG) {
		// leitura grande: direto, depois sobrepoe o que estiver pendente no cache
		if (!devReadAny(dev, buf, sector, count)) rc = R_ERROR;
		else if (g_dirty) {
			for (uint64_t c = sector / CHUNK; c <= (sector + count - 1) / CHUNK; ++c) {
				auto it = g_map.find((uint64_t(pdrv) << 56) | c);
				if (it == g_map.end()) continue;
				Entry& e = g_ent[it->second];
				if (e.dirtyLo < 0) continue;
				for (int s = e.dirtyLo; s <= e.dirtyHi; ++s) {
					uint64_t abs = c * CHUNK + unsigned(s);
					if (abs >= sector && abs < sector + count)
						memcpy(buf + (abs - sector) * SS, e.data + s * SS, SS);
				}
			}
		}
	} else {
		uint64_t s = sector; unsigned left = count; unsigned char* out = buf;
		while (left) {
			uint64_t c = s / CHUNK; unsigned off = unsigned(s % CHUNK);
			unsigned n = std::min(left, CHUNK - off);
			bool ok; Entry* e = getChunk(pdrv, dev, c, true, ok);
			if (!e || off + n > e->valid) { rc = R_ERROR; break; }
			memcpy(out, e->data + off * SS, size_t(n) * SS);
			s += n; left -= n; out += size_t(n) * SS;
			if (!ok) rc = R_ERROR;
		}
	}
	g_busy = false;
	return rc;
}

int cacheWrite(unsigned char pdrv, CDevice* dev, const unsigned char* buf, unsigned long long sector, unsigned count)
{
	++g_st.fsWriteCalls; g_st.fsWriteSect += count;
	if (!g_on || g_busy) return devWriteAny(dev, buf, sector, count) ? R_OK : R_ERROR;
	g_busy = true;
	int rc = R_OK;
	if (count >= BIG) {
		// gravacao grande: direto, e atualiza os blocos que estiverem no cache
		if (!devWriteAny(dev, buf, sector, count)) rc = R_ERROR;
		for (uint64_t c = sector / CHUNK; c <= (sector + count - 1) / CHUNK; ++c) {
			auto it = g_map.find((uint64_t(pdrv) << 56) | c);
			if (it == g_map.end()) continue;
			Entry& e = g_ent[it->second];
			for (unsigned s = 0; s < e.valid; ++s) {
				uint64_t abs = c * CHUNK + s;
				if (abs >= sector && abs < sector + count) memcpy(e.data + s * SS, buf + (abs - sector) * SS, SS);
			}
		}
	} else {
		uint64_t s = sector; unsigned left = count; const unsigned char* in = buf;
		while (left) {
			uint64_t c = s / CHUNK; unsigned off = unsigned(s % CHUNK);
			unsigned n = std::min(left, CHUNK - off);
			bool full = off == 0 && n == CHUNK;
			bool ok; Entry* e = getChunk(pdrv, dev, c, !full, ok);
			if (!e || off + n > e->valid) { rc = R_ERROR; break; }
			memcpy(e->data + off * SS, in, size_t(n) * SS);
			if (e->dirtyLo < 0) { ++g_dirty; e->dirtyLo = int(off); e->dirtyHi = int(off + n - 1); if (g_dirty == 1) g_firstDirty = now(); }
			else { e->dirtyLo = std::min(e->dirtyLo, int(off)); e->dirtyHi = std::max(e->dirtyHi, int(off + n - 1)); }
			s += n; left -= n; in += size_t(n) * SS;
			if (!ok) rc = R_ERROR;
		}
		g_lastWrite = now();
	}
	g_busy = false;
	return rc;
}

int cacheSync(unsigned char pdrv)
{
	if (g_busy) return R_OK;
	g_busy = true;
	bool ok = flushAll(pdrv);
	g_busy = false;
	return ok ? R_OK : R_ERROR;
}

} // namespace

extern "C" void sdcache_install(void)
{
	if (!g_ent) {
		g_ent = new Entry[NCHUNKS];
		g_free.reserve(NCHUNKS);
		for (int i = int(NCHUNKS) - 1; i >= 0; --i) g_free.push_back(i);
		g_map.reserve(NCHUNKS * 2);
	}
	fatfs_cache_read = cacheRead;
	fatfs_cache_write = cacheWrite;
	fatfs_cache_sync = cacheSync;
}

extern "C" void sdcache_enable(int on)
{
	if (!on && g_on) sdcache_flush();
	g_on = on != 0;
}

extern "C" int sdcache_enabled(void) { return g_on; }

extern "C" void sdcache_flush(void)
{
	if (!g_ent || g_busy) return;
	g_busy = true;
	flushAll(-1);
	g_busy = false;
}

extern "C" unsigned sdcache_pending(void) { return g_dirty; }

extern "C" void sdcache_service(void)
{
	if (!g_dirty || g_busy) return;
	uint64_t t = now();
	if (t - g_lastWrite >= IDLE_US || t - g_firstDirty >= MAXAGE_US) sdcache_flush();
}

extern "C" void sdcache_stats(char* buf, unsigned size, int reset)
{
	auto kb = [](uint64_t sect) { return (unsigned long long)(sect / 2); };
	auto rate = [](uint64_t sect, uint64_t us) { return us ? (unsigned long long)(sect * 512ull * 1000000ull / us / 1024ull) : 0ull; };
	snprintf(buf, size,
		"cache %s (%u KB)  pendentes: %u blocos\n"
		"FatFs pediu: %llu leituras (%llu KB), %llu gravacoes (%llu KB)\n"
		"cartao:  %llu leituras (%llu KB, %llu ms, %llu KB/s)\n"
		"         %llu gravacoes (%llu KB, %llu ms, %llu KB/s)\n"
		"cache: %llu acertos, %llu faltas, %llu descargas",
		g_on ? "ligado" : "desligado", NCHUNKS * CHUNK * SS / 1024, g_dirty,
		(unsigned long long)g_st.fsReadCalls, kb(g_st.fsReadSect),
		(unsigned long long)g_st.fsWriteCalls, kb(g_st.fsWriteSect),
		(unsigned long long)g_st.devReadCmds, kb(g_st.devReadSect), (unsigned long long)(g_st.devReadUs / 1000), rate(g_st.devReadSect, g_st.devReadUs),
		(unsigned long long)g_st.devWriteCmds, kb(g_st.devWriteSect), (unsigned long long)(g_st.devWriteUs / 1000), rate(g_st.devWriteSect, g_st.devWriteUs),
		(unsigned long long)g_st.hits, (unsigned long long)g_st.misses, (unsigned long long)g_st.flushes);
	if (reset) g_st = Stats{};
}
