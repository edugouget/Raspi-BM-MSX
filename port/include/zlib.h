/*
 * MSXPi mini-zlib
 * ---------------
 * Implementacao propria e compacta do subconjunto da API zlib usado pelo
 * openMSX. Nao e a zlib original:
 *   - inflate: completo (blocos stored, Huffman fixo e dinamico) com
 *     cabecalhos raw (windowBits < 0), zlib e gzip (windowBits + 16 / +32)
 *   - deflate/compress/gz*: geram fluxos VALIDOS mas sem compressao
 *     (blocos "stored"), o que basta para savestates e imagens gravadas.
 */
#ifndef MSXPI_MINI_ZLIB_H
#define MSXPI_MINI_ZLIB_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZLIB_VERSION "1.3.2-msxpi"
#define MAX_WBITS 15

#define Z_NO_FLUSH      0
#define Z_PARTIAL_FLUSH 1
#define Z_SYNC_FLUSH    2
#define Z_FULL_FLUSH    3
#define Z_FINISH        4

#define Z_OK            0
#define Z_STREAM_END    1
#define Z_NEED_DICT     2
#define Z_ERRNO        (-1)
#define Z_STREAM_ERROR (-2)
#define Z_DATA_ERROR   (-3)
#define Z_MEM_ERROR    (-4)
#define Z_BUF_ERROR    (-5)
#define Z_VERSION_ERROR (-6)

#define Z_NO_COMPRESSION       0
#define Z_BEST_SPEED           1
#define Z_BEST_COMPRESSION     9
#define Z_DEFAULT_COMPRESSION (-1)
#define Z_DEFAULT_STRATEGY     0
#define Z_DEFLATED             8
#define Z_NULL                 0

typedef unsigned char  Byte;
typedef Byte           Bytef;
typedef unsigned int   uInt;
typedef unsigned long  uLong;
typedef uLong          uLongf;
typedef void*          voidpf;
typedef const void*    voidpc;
typedef char           charf;
typedef int            intf;

typedef voidpf (*alloc_func)(voidpf opaque, uInt items, uInt size);
typedef void   (*free_func)(voidpf opaque, voidpf address);

typedef struct z_stream_s {
	const Bytef* next_in;
	uInt avail_in;
	uLong total_in;
	Bytef* next_out;
	uInt avail_out;
	uLong total_out;
	const char* msg;
	void* state;
	alloc_func zalloc;
	free_func zfree;
	voidpf opaque;
	int data_type;
	uLong adler;
	uLong reserved;
} z_stream;
typedef z_stream* z_streamp;

const char* zlibVersion(void);
const char* zError(int err);

int inflateInit(z_streamp strm);
int inflateInit2(z_streamp strm, int windowBits);
int inflate(z_streamp strm, int flush);
int inflateReset(z_streamp strm);
int inflateEnd(z_streamp strm);

int deflateInit(z_streamp strm, int level);
int deflateInit2(z_streamp strm, int level, int method, int windowBits, int memLevel, int strategy);
int deflate(z_streamp strm, int flush);
int deflateReset(z_streamp strm);
int deflateEnd(z_streamp strm);
uLong deflateBound(z_streamp strm, uLong sourceLen);

uLong compressBound(uLong sourceLen);
int compress(Bytef* dest, uLongf* destLen, const Bytef* source, uLong sourceLen);
int compress2(Bytef* dest, uLongf* destLen, const Bytef* source, uLong sourceLen, int level);
int uncompress(Bytef* dest, uLongf* destLen, const Bytef* source, uLong sourceLen);

uLong crc32(uLong crc, const Bytef* buf, uInt len);
uLong adler32(uLong adler, const Bytef* buf, uInt len);

typedef struct gzFile_s* gzFile;
gzFile gzdopen(int fd, const char* mode);
gzFile gzopen(const char* path, const char* mode);
int gzwrite(gzFile file, voidpc buf, unsigned len);
int gzputc(gzFile file, int c);
int gzclose(gzFile file);

#ifdef __cplusplus
}
#endif

#endif
