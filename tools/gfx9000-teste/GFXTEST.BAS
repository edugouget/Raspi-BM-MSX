10 ' TESTE DO GFX9000 (V9990) - MSXPi
20 ' Desenha barras coloridas com o blitter do V9990 em modo B1 (256x212, 256 cores)
30 IF INP(&H65)=255 THEN PRINT "GFX9000 NAO ENCONTRADO.":PRINT "Ligue a extensao gfx9000":PRINT "no menu F12 > Extensoes.":END
40 PRINT "GFX9000 encontrado.":PRINT "Desenhando no V9990...":PRINT "Aperte uma tecla para sair."
50 OUT &H67,2:OUT &H67,0:' reset do V9990
60 R=6:V=&H83:GOSUB 1000:' modo bitmap, 256 pontos, 8 bits/ponto
70 R=7:V=0:GOSUB 1000:' 60 Hz, sem entrelacamento
80 R=13:V=0:GOSUB 1000:' 256 cores diretas (GGGBBBRR)
90 R=15:V=0:GOSUB 1000:' borda preta
100 R=8:V=&HC2:GOSUB 1000:' liga a tela do V9990
110 X=0:Y=0:W=256:H=212:C=0:GOSUB 2000:' limpa
120 FOR I=0 TO 7:READ C:X=I*32:Y=8:W=32:H=130:GOSUB 2000:NEXT
130 DATA &HFF,&HE3,&HFC,&HE0,&H1F,&H03,&H1C,&H49
140 FOR I=0 TO 255:X=I:Y=146:W=1:H=30:C=I:GOSUB 2000:NEXT:' as 256 cores
150 FOR I=0 TO 7:X=I*32:Y=184:W=32:H=20:C=I*36:GOSUB 2000:NEXT:' 8 tons
160 A$=INPUT$(1)
170 R=8:V=0:GOSUB 1000:' desliga a tela do V9990 (volta para o MSX)
180 PRINT "Fim do teste.":PRINT "Viu as barras? GFX9000 ok.":END
1000 OUT &H64,R:OUT &H63,V:RETURN
2000 ' LMMV: preenche retangulo X,Y,W,H com a cor C
2010 IF INP(&H65) AND 1 THEN 2010
2020 OUT &H64,36:OUT &H63,X AND 255:OUT &H63,X\256:OUT &H63,Y AND 255:OUT &H63,Y\256
2030 OUT &H63,W AND 255:OUT &H63,W\256:OUT &H63,H AND 255:OUT &H63,H\256
2040 OUT &H63,0:OUT &H63,&HC:OUT &H63,255:OUT &H63,255:OUT &H63,C:OUT &H63,C
2050 OUT &H64,52:OUT &H63,&H20:RETURN
