# MSXPi - mbedTLS (ja incluido no circle-stdlib) como biblioteca para HTTPS
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
include $(ROOT)/ext/circle-stdlib/Config.mk
export PATH := $(firstword $(wildcard $(ROOT)/toolchain/*/bin)):$(PATH)

SRC := $(ROOT)/ext/circle-stdlib/libs/mbedtls/library
OBJ := $(ROOT)/build/mbedtls
LIB := $(ROOT)/build/libmbedtls.a
CFG := $(ROOT)/port/mbedtls/msxpi_tls_config.h
NAMES := aes asn1parse asn1write base64 bignum chacha20 chachapoly cipher cipher_wrap constant_time \
         ctr_drbg ecdh ecdsa ecp ecp_curves entropy entropy_poll gcm md oid pem pk pk_wrap pkparse \
         platform platform_util poly1305 rsa rsa_internal sha1 sha256 sha512 \
         ssl_ciphersuites ssl_cli ssl_msg ssl_tls x509 x509_crt
OBJS := $(NAMES:%=$(OBJ)/%.o)

$(LIB): $(OBJS)
	@echo "  AR    libmbedtls.a"; rm -f $@; $(TOOLPREFIX)ar cr $@ $(OBJS)

$(OBJ)/%.o: $(SRC)/%.c $(CFG)
	@mkdir -p $(OBJ)
	@echo "  CC    mbedtls/$*.c"
	@$(TOOLPREFIX)gcc $(ARCH) -O3 -g0 -fsigned-char $(CFLAGS) -D__circle__ \
		-I$(ROOT)/port/mbedtls -I$(ROOT)/ext/circle-stdlib/libs/mbedtls/include \
		-DMBEDTLS_CONFIG_FILE='<msxpi_tls_config.h>' -c -o $@ $<
