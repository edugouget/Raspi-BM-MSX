/* MSXPi: newlib-circle nao tem sockets de dominio UNIX; so a declaracao. */
#ifndef MSXPI_SYS_UN_H
#define MSXPI_SYS_UN_H
#include <sys/socket.h>
struct sockaddr_un { sa_family_t sun_family; char sun_path[108]; };
#endif
