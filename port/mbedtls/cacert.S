// autoridades certificadoras (pacote ca-certificates da Mozilla), em PEM com 0 no fim
	.section .rodata
	.balign 8
	.globl msxpi_cacert, msxpi_cacert_end
msxpi_cacert:
	.incbin "port/mbedtls/cacert.pem"
	.byte 0
msxpi_cacert_end:
	.balign 4
