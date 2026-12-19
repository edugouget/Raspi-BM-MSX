// MSXPi mini-zlib: veja port/include/zlib.h
#include <zlib.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <vector>

// ---------------------------------------------------------------- checksums

static uint32_t crcTable[256];
static bool crcInit = false;

extern "C" uLong crc32(uLong crc, const Bytef* buf, uInt len)
{
	if (!crcInit) {
		for (uint32_t n = 0; n < 256; ++n) {
			uint32_t c = n;
			for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
			crcTable[n] = c;
		}
		crcInit = true;
	}
	if (!buf) return 0;
	uint32_t c = uint32_t(crc) ^ 0xFFFFFFFFu;
	for (uInt i = 0; i < len; ++i) c = crcTable[(c ^ buf[i]) & 0xFF] ^ (c >> 8);
	return c ^ 0xFFFFFFFFu;
}

extern "C" uLong adler32(uLong adler, const Bytef* buf, uInt len)
{
	if (!buf) return 1;
	uint32_t a = adler & 0xFFFF, b = (adler >> 16) & 0xFFFF;
	for (uInt i = 0; i < len; ++i) {
		a = (a + buf[i]) % 65521;
		b = (b + a) % 65521;
	}
	return (b << 16) | a;
}

extern "C" const char* zlibVersion() { return ZLIB_VERSION; }
extern "C" const char* zError(int err)
{
	switch (err) {
	case Z_OK: return "";
	case Z_STREAM_END: return "stream end";
	case Z_NEED_DICT: return "need dictionary";
	case Z_ERRNO: return "file error";
	case Z_STREAM_ERROR: return "stream error";
	case Z_DATA_ERROR: return "data error";
	case Z_MEM_ERROR: return "insufficient memory";
	case Z_BUF_ERROR: return "buffer error";
	case Z_VERSION_ERROR: return "incompatible version";
	default: return "unknown error";
	}
}

// ------------------------------------------------------------------ inflate

namespace {

enum class Res { Ok, NeedInput, Error };

struct Huffman {
	uint16_t count[16];
	uint16_t symbol[320];
};

struct BitReader {
	const uint8_t* in; size_t len; size_t pos = 0;
	uint32_t bitbuf = 0; int bitcnt = 0;
	bool eof = false;

	int bits(int need) {
		uint32_t val = bitbuf;
		while (bitcnt < need) {
			if (pos >= len) { eof = true; return 0; }
			val |= uint32_t(in[pos++]) << bitcnt;
			bitcnt += 8;
		}
		bitbuf = val >> need;
		bitcnt -= need;
		return int(val & ((1u << need) - 1));
	}
	void align() { bitbuf = 0; bitcnt = 0; }
};

int buildHuffman(Huffman& h, const uint16_t* length, int n)
{
	memset(h.count, 0, sizeof(h.count));
	for (int s = 0; s < n; ++s) h.count[length[s]]++;
	if (h.count[0] == n) return 0;
	int left = 1;
	for (int len = 1; len < 16; ++len) {
		left <<= 1;
		left -= h.count[len];
		if (left < 0) return left;
	}
	uint16_t offs[16];
	offs[1] = 0;
	for (int len = 1; len < 15; ++len) offs[len + 1] = offs[len] + h.count[len];
	for (int s = 0; s < n; ++s) if (length[s]) h.symbol[offs[length[s]]++] = uint16_t(s);
	return left;
}

int decodeSym(BitReader& br, const Huffman& h)
{
	int code = 0, first = 0, index = 0;
	for (int len = 1; len < 16; ++len) {
		code |= br.bits(1);
		if (br.eof) return -1;
		int count = h.count[len];
		if (code - count < first) return h.symbol[index + (code - first)];
		index += count; first += count;
		first <<= 1; code <<= 1;
	}
	return -2;
}

const uint16_t lbase[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
const uint16_t lext[29]  = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
const uint16_t dbase[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
const uint16_t dext[30]  = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};

Res codes(BitReader& br, std::vector<uint8_t>& out, const Huffman& lc, const Huffman& dc)
{
	while (true) {
		int sym = decodeSym(br, lc);
		if (sym == -1) return Res::NeedInput;
		if (sym < 0) return Res::Error;
		if (sym < 256) { out.push_back(uint8_t(sym)); continue; }
		if (sym == 256) return Res::Ok;
		sym -= 257;
		if (sym >= 29) return Res::Error;
		int len = lbase[sym] + br.bits(lext[sym]);
		int ds = decodeSym(br, dc);
		if (ds == -1 || br.eof) return Res::NeedInput;
		if (ds < 0 || ds >= 30) return Res::Error;
		size_t dist = dbase[ds] + br.bits(dext[ds]);
		if (br.eof) return Res::NeedInput;
		if (dist > out.size()) return Res::Error;
		size_t from = out.size() - dist;
		for (int k = 0; k < len; ++k) out.push_back(out[from + k]);
	}
}

// decodifica um fluxo deflate raw completo
Res inflateRaw(BitReader& br, std::vector<uint8_t>& out)
{
	static Huffman fixedL, fixedD;
	static bool fixedInit = false;
	if (!fixedInit) {
		uint16_t l[288];
		int s = 0;
		for (; s < 144; ++s) l[s] = 8;
		for (; s < 256; ++s) l[s] = 9;
		for (; s < 280; ++s) l[s] = 7;
		for (; s < 288; ++s) l[s] = 8;
		buildHuffman(fixedL, l, 288);
		for (s = 0; s < 30; ++s) l[s] = 5;
		buildHuffman(fixedD, l, 30);
		fixedInit = true;
	}
	int last;
	do {
		last = br.bits(1);
		int type = br.bits(2);
		if (br.eof) return Res::NeedInput;
		if (type == 0) {
			br.align();
			if (br.pos + 4 > br.len) return Res::NeedInput;
			unsigned len = br.in[br.pos] | (br.in[br.pos + 1] << 8);
			unsigned nlen = br.in[br.pos + 2] | (br.in[br.pos + 3] << 8);
			if (len != (~nlen & 0xFFFF)) return Res::Error;
			br.pos += 4;
			if (br.pos + len > br.len) return Res::NeedInput;
			out.insert(out.end(), br.in + br.pos, br.in + br.pos + len);
			br.pos += len;
		} else if (type == 1) {
			if (Res r = codes(br, out, fixedL, fixedD); r != Res::Ok) return r;
		} else if (type == 2) {
			static const uint8_t order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
			int nlen = br.bits(5) + 257, ndist = br.bits(5) + 1, ncode = br.bits(4) + 4;
			if (br.eof) return Res::NeedInput;
			if (nlen > 286 || ndist > 30) return Res::Error;
			uint16_t lengths[320] = {};
			for (int k = 0; k < ncode; ++k) lengths[order[k]] = uint16_t(br.bits(3));
			if (br.eof) return Res::NeedInput;
			Huffman lencode, distcode;
			if (buildHuffman(lencode, lengths, 19) != 0) return Res::Error;
			int idx = 0;
			while (idx < nlen + ndist) {
				int sym = decodeSym(br, lencode);
				if (sym == -1) return Res::NeedInput;
				if (sym < 0) return Res::Error;
				if (sym < 16) { lengths[idx++] = uint16_t(sym); continue; }
				int len = 0, rep;
				if (sym == 16) { if (idx == 0) return Res::Error; len = lengths[idx - 1]; rep = 3 + br.bits(2); }
				else if (sym == 17) rep = 3 + br.bits(3);
				else rep = 11 + br.bits(7);
				if (br.eof) return Res::NeedInput;
				if (idx + rep > nlen + ndist) return Res::Error;
				while (rep--) lengths[idx++] = uint16_t(len);
			}
			if (lengths[256] == 0) return Res::Error;
			Huffman lc, dc;
			int e1 = buildHuffman(lc, lengths, nlen);
			if (e1 < 0 || (e1 > 0 && nlen - lc.count[0] != 1)) return Res::Error;
			int e2 = buildHuffman(dc, lengths + nlen, ndist);
			if (e2 < 0 || (e2 > 0 && ndist - dc.count[0] != 1)) return Res::Error;
			if (Res r = codes(br, out, lc, dc); r != Res::Ok) return r;
		} else {
			return Res::Error;
		}
	} while (!last);
	return Res::Ok;
}

struct InflateState {
	int wrap;                  // 0 raw, 1 zlib, 2 gzip, 3 auto (zlib/gzip)
	std::vector<uint8_t> input;
	std::vector<uint8_t> output;
	size_t delivered = 0;
	bool done = false;
};

// processa cabecalho/rodape conforme 'wrap'; devolve Ok, NeedInput ou Error
Res decodeAll(InflateState& st)
{
	BitReader br{st.input.data(), st.input.size()};
	int wrap = st.wrap;
	if (wrap == 3) {
		if (st.input.size() < 2) return Res::NeedInput;
		wrap = (st.input[0] == 0x1f && st.input[1] == 0x8b) ? 2 : 1;
	}
	if (wrap == 1) {
		if (br.len < 2) return Res::NeedInput;
		unsigned cmf = br.in[0], flg = br.in[1];
		if ((cmf & 0x0f) != 8 || ((cmf << 8) | flg) % 31) return Res::Error;
		if (flg & 0x20) return Res::Error; // dicionario predefinido nao suportado
		br.pos = 2;
	} else if (wrap == 2) {
		if (br.len < 10) return Res::NeedInput;
		if (br.in[0] != 0x1f || br.in[1] != 0x8b || br.in[2] != 8) return Res::Error;
		unsigned flg = br.in[3];
		size_t p = 10;
		if (flg & 4) { if (p + 2 > br.len) return Res::NeedInput; p += 2 + (br.in[p] | (br.in[p + 1] << 8)); }
		if (flg & 8) { while (p < br.len && br.in[p]) ++p; ++p; }
		if (flg & 16) { while (p < br.len && br.in[p]) ++p; ++p; }
		if (flg & 2) p += 2;
		if (p > br.len) return Res::NeedInput;
		br.pos = p;
	}
	st.output.clear();
	Res r = inflateRaw(br, st.output);
	if (r != Res::Ok) return r;
	br.align();
	if (wrap == 1) {
		if (br.pos + 4 > br.len) return Res::NeedInput;
		uint32_t a = (uint32_t(br.in[br.pos]) << 24) | (br.in[br.pos + 1] << 16) | (br.in[br.pos + 2] << 8) | br.in[br.pos + 3];
		if (a != adler32(adler32(0, nullptr, 0), st.output.data(), uInt(st.output.size()))) return Res::Error;
	} else if (wrap == 2) {
		if (br.pos + 8 > br.len) return Res::NeedInput;
		uint32_t c = br.in[br.pos] | (br.in[br.pos + 1] << 8) | (br.in[br.pos + 2] << 16) | (uint32_t(br.in[br.pos + 3]) << 24);
		if (c != crc32(0, st.output.data(), uInt(st.output.size()))) return Res::Error;
	}
	return Res::Ok;
}

} // namespace

extern "C" int inflateInit2(z_streamp strm, int windowBits)
{
	if (!strm) return Z_STREAM_ERROR;
	auto* st = new InflateState();
	st->wrap = windowBits < 0 ? 0 : windowBits >= 32 ? 3 : windowBits >= 16 ? 2 : 1;
	strm->state = st;
	strm->total_in = strm->total_out = 0;
	strm->msg = nullptr;
	return Z_OK;
}
extern "C" int inflateInit(z_streamp strm) { return inflateInit2(strm, MAX_WBITS); }
extern "C" int inflateReset(z_streamp strm)
{
	auto* st = static_cast<InflateState*>(strm->state);
	if (!st) return Z_STREAM_ERROR;
	int wrap = st->wrap;
	*st = InflateState();
	st->wrap = wrap;
	strm->total_in = strm->total_out = 0;
	return Z_OK;
}
extern "C" int inflateEnd(z_streamp strm)
{
	if (!strm || !strm->state) return Z_STREAM_ERROR;
	delete static_cast<InflateState*>(strm->state);
	strm->state = nullptr;
	return Z_OK;
}
extern "C" int inflate(z_streamp strm, int /*flush*/)
{
	auto* st = static_cast<InflateState*>(strm ? strm->state : nullptr);
	if (!st) return Z_STREAM_ERROR;
	if (!st->done) {
		if (strm->avail_in) {
			st->input.insert(st->input.end(), strm->next_in, strm->next_in + strm->avail_in);
			strm->next_in += strm->avail_in;
			strm->total_in += strm->avail_in;
			strm->avail_in = 0;
		}
		Res r = decodeAll(*st);
		if (r == Res::Error) { strm->msg = "invalid compressed data"; return Z_DATA_ERROR; }
		if (r == Res::NeedInput) return Z_BUF_ERROR;
		st->done = true;
		st->input.clear(); st->input.shrink_to_fit();
	}
	size_t remaining = st->output.size() - st->delivered;
	size_t n = remaining < strm->avail_out ? remaining : strm->avail_out;
	memcpy(strm->next_out, st->output.data() + st->delivered, n);
	st->delivered += n;
	strm->next_out += n;
	strm->avail_out -= uInt(n);
	strm->total_out += n;
	return st->delivered == st->output.size() ? Z_STREAM_END : Z_OK;
}

// ------------------------------------------------------- deflate (stored)

namespace {

struct DeflateState {
	int wrap;                       // 0 raw, 1 zlib, 2 gzip
	bool headerDone = false;
	bool finished = false;
	uint32_t check;
	uint32_t isize = 0;
	std::vector<uint8_t> pending;   // entrada ainda nao emitida
	std::vector<uint8_t> out;       // saida aguardando espaco
	size_t outPos = 0;
};

void emitStored(DeflateState& st, const uint8_t* data, size_t len, bool final)
{
	do {
		size_t n = len > 65535 ? 65535 : len;
		bool last = final && n == len;
		st.out.push_back(last ? 1 : 0);
		st.out.push_back(uint8_t(n)); st.out.push_back(uint8_t(n >> 8));
		st.out.push_back(uint8_t(~n)); st.out.push_back(uint8_t(~n >> 8));
		st.out.insert(st.out.end(), data, data + n);
		data += n; len -= n;
	} while (len);
}

void put32be(std::vector<uint8_t>& v, uint32_t x) { for (int s = 24; s >= 0; s -= 8) v.push_back(uint8_t(x >> s)); }
void put32le(std::vector<uint8_t>& v, uint32_t x) { for (int s = 0; s < 32; s += 8) v.push_back(uint8_t(x >> s)); }

void header(DeflateState& st)
{
	if (st.headerDone) return;
	st.headerDone = true;
	if (st.wrap == 1) { st.out.push_back(0x78); st.out.push_back(0x01); }
	else if (st.wrap == 2) {
		const uint8_t h[10] = {0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 3};
		st.out.insert(st.out.end(), h, h + 10);
	}
}

void trailer(DeflateState& st)
{
	if (st.wrap == 1) put32be(st.out, st.check);
	else if (st.wrap == 2) { put32le(st.out, st.check); put32le(st.out, st.isize); }
}

} // namespace

extern "C" int deflateInit2(z_streamp strm, int, int method, int windowBits, int, int)
{
	if (!strm || method != Z_DEFLATED) return Z_STREAM_ERROR;
	auto* st = new DeflateState();
	st->wrap = windowBits < 0 ? 0 : windowBits >= 16 ? 2 : 1;
	st->check = st->wrap == 2 ? crc32(0, nullptr, 0) : adler32(0, nullptr, 0);
	strm->state = st;
	strm->total_in = strm->total_out = 0;
	return Z_OK;
}
extern "C" int deflateInit(z_streamp strm, int level)
{
	return deflateInit2(strm, level, Z_DEFLATED, MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
}
extern "C" int deflateReset(z_streamp strm)
{
	auto* st = static_cast<DeflateState*>(strm ? strm->state : nullptr);
	if (!st) return Z_STREAM_ERROR;
	int wrap = st->wrap;
	*st = DeflateState();
	st->wrap = wrap;
	st->check = wrap == 2 ? crc32(0, nullptr, 0) : adler32(0, nullptr, 0);
	strm->total_in = strm->total_out = 0;
	return Z_OK;
}
extern "C" int deflateEnd(z_streamp strm)
{
	if (!strm || !strm->state) return Z_STREAM_ERROR;
	delete static_cast<DeflateState*>(strm->state);
	strm->state = nullptr;
	return Z_OK;
}
extern "C" uLong deflateBound(z_streamp, uLong n) { return compressBound(n) + 18; }

extern "C" int deflate(z_streamp strm, int flush)
{
	auto* st = static_cast<DeflateState*>(strm ? strm->state : nullptr);
	if (!st) return Z_STREAM_ERROR;
	if (strm->avail_in) {
		st->check = st->wrap == 2 ? crc32(st->check, strm->next_in, strm->avail_in)
		                          : adler32(st->check, strm->next_in, strm->avail_in);
		st->isize += strm->avail_in;
		st->pending.insert(st->pending.end(), strm->next_in, strm->next_in + strm->avail_in);
		strm->next_in += strm->avail_in;
		strm->total_in += strm->avail_in;
		strm->avail_in = 0;
	}
	header(*st);
	if (flush == Z_FINISH && !st->finished) {
		emitStored(*st, st->pending.data(), st->pending.size(), true);
		st->pending.clear();
		trailer(*st);
		st->finished = true;
	} else if (flush != Z_NO_FLUSH && !st->finished) {
		emitStored(*st, st->pending.data(), st->pending.size(), false);
		st->pending.clear();
	} else if (st->pending.size() >= 65535) {
		emitStored(*st, st->pending.data(), st->pending.size(), false);
		st->pending.clear();
	}
	size_t avail = st->out.size() - st->outPos;
	size_t n = avail < strm->avail_out ? avail : strm->avail_out;
	memcpy(strm->next_out, st->out.data() + st->outPos, n);
	st->outPos += n;
	strm->next_out += n; strm->avail_out -= uInt(n); strm->total_out += n;
	if (st->outPos == st->out.size()) { st->out.clear(); st->outPos = 0; }
	if (st->finished && st->out.empty()) return Z_STREAM_END;
	return (n == 0 && flush != Z_FINISH && avail == 0) ? Z_BUF_ERROR : Z_OK;
}

extern "C" uLong compressBound(uLong n) { return n + (n / 65535 + 1) * 5 + 6; }

extern "C" int compress2(Bytef* dest, uLongf* destLen, const Bytef* source, uLong sourceLen, int level)
{
	z_stream s = {};
	deflateInit(&s, level);
	s.next_in = source; s.avail_in = uInt(sourceLen);
	s.next_out = dest; s.avail_out = uInt(*destLen);
	int r = deflate(&s, Z_FINISH);
	*destLen = s.total_out;
	deflateEnd(&s);
	return r == Z_STREAM_END ? Z_OK : Z_BUF_ERROR;
}
extern "C" int compress(Bytef* dest, uLongf* destLen, const Bytef* source, uLong sourceLen)
{
	return compress2(dest, destLen, source, sourceLen, Z_DEFAULT_COMPRESSION);
}
extern "C" int uncompress(Bytef* dest, uLongf* destLen, const Bytef* source, uLong sourceLen)
{
	z_stream s = {};
	inflateInit(&s);
	s.next_in = source; s.avail_in = uInt(sourceLen);
	s.next_out = dest; s.avail_out = uInt(*destLen);
	int r = inflate(&s, Z_FINISH);
	*destLen = s.total_out;
	inflateEnd(&s);
	if (r == Z_STREAM_END) return Z_OK;
	if (r == Z_OK) return Z_BUF_ERROR;   // saida nao coube
	return r;
}

// --------------------------------------------------------- gz (so escrita)

struct gzFile_s {
	int fd;
	z_stream strm;
};

static int gzFlushOut(gzFile f, int flush)
{
	uint8_t buf[4096];
	int r;
	do {
		f->strm.next_out = buf; f->strm.avail_out = sizeof(buf);
		r = deflate(&f->strm, flush);
		size_t n = sizeof(buf) - f->strm.avail_out;
		if (n && write(f->fd, buf, n) != ssize_t(n)) return Z_ERRNO;
	} while (f->strm.avail_out == 0 || (flush == Z_FINISH && r != Z_STREAM_END));
	return Z_OK;
}

extern "C" gzFile gzdopen(int fd, const char* mode)
{
	if (fd < 0 || !mode || !strchr(mode, 'w')) return nullptr;
	auto* f = new gzFile_s{};
	f->fd = fd;
	deflateInit2(&f->strm, Z_DEFAULT_COMPRESSION, Z_DEFLATED, MAX_WBITS + 16, 8, Z_DEFAULT_STRATEGY);
	return f;
}
extern "C" gzFile gzopen(const char* path, const char* mode)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) return nullptr;
	gzFile f = gzdopen(fd, mode);
	if (!f) close(fd);
	return f;
}
extern "C" int gzwrite(gzFile f, voidpc buf, unsigned len)
{
	if (!f) return 0;
	f->strm.next_in = static_cast<const Bytef*>(buf);
	f->strm.avail_in = len;
	if (gzFlushOut(f, Z_NO_FLUSH) != Z_OK) return 0;
	return int(len);
}
extern "C" int gzputc(gzFile f, int c)
{
	unsigned char ch = uint8_t(c);
	return gzwrite(f, &ch, 1) == 1 ? ch : -1;
}
extern "C" int gzclose(gzFile f)
{
	if (!f) return Z_STREAM_ERROR;
	int r = gzFlushOut(f, Z_FINISH);
	deflateEnd(&f->strm);
	if (close(f->fd) != 0 && r == Z_OK) r = Z_ERRNO;
	delete f;
	return r;
}
