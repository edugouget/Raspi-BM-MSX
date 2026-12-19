#include <zlib.h>
#include <cstdio>
#include <vector>
#include <cstring>
#include <string>
static std::vector<unsigned char> rd(const char* p){FILE*f=fopen(p,"rb");std::vector<unsigned char> v;int c;while((c=fgetc(f))!=EOF)v.push_back(c);fclose(f);return v;}
static int fails=0;
static void t(const char* name, const std::vector<unsigned char>& in, int wbits, const std::vector<unsigned char>& plain){
	z_stream s={}; inflateInit2(&s,wbits); s.next_in=in.data(); s.avail_in=in.size();
	std::vector<unsigned char> out(1000); s.next_out=out.data(); s.avail_out=out.size();
	int r; while((r=inflate(&s,Z_NO_FLUSH))==Z_OK){ size_t old=out.size(); out.resize(old*2); s.next_out=out.data()+s.total_out; s.avail_out=out.size()-s.total_out; }
	out.resize(s.total_out); inflateEnd(&s);
	bool ok = r==Z_STREAM_END && out==plain; printf("%s %s\n", ok?"OK  ":"FAIL", name); fails+=!ok;
}
int main(int, char** argv){
	std::string d=argv[1]; auto plain=rd((d+"/plain.bin").c_str());
	t("zlib nivel 9", rd((d+"/z.bin").c_str()), 15, plain);
	t("zlib nivel 1", rd((d+"/z1.bin").c_str()), 15, plain);
	t("gzip", rd((d+"/gz.bin").c_str()), 15+16, plain);
	t("gzip auto", rd((d+"/gz.bin").c_str()), 15+32, plain);
	t("raw", rd((d+"/raw.bin").c_str()), -15, plain);
	std::vector<unsigned char> c(compressBound(plain.size())); uLongf cl=c.size();
	int r=compress2(c.data(),&cl,plain.data(),plain.size(),9); c.resize(cl);
	std::vector<unsigned char> u(plain.size()); uLongf ul=u.size();
	int r2=uncompress(u.data(),&ul,c.data(),c.size());
	bool ok=r==Z_OK&&r2==Z_OK&&u==plain; printf("%s compress2/uncompress roundtrip\n", ok?"OK  ":"FAIL"); fails+=!ok;
	FILE* f=fopen((d+"/ours.z").c_str(),"wb"); fwrite(c.data(),1,c.size(),f); fclose(f);
	gzFile g=gzopen((d+"/ours.gz").c_str(),"wb9"); gzwrite(g,plain.data(),100000); for(size_t i=100000;i<plain.size();++i) gzputc(g,plain[i]); gzclose(g);
	return fails;
}
