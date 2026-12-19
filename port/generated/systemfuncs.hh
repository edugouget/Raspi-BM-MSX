// Gerado para MSXPi (bare-metal / newlib)
// ftruncate existe na cola newlib do Circle (f_lseek + f_truncate do FatFs).
// Sem ele o openMSX cria imagens de HD gravando zeros de 4 KB em 4 KB
// (FileBase::truncate): 100 MB levam minutos no Pi e parece travado.
#define HAVE_FTRUNCATE 1
#define HAVE_MMAP 0
