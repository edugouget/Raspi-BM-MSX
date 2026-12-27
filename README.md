# MSXPi — emulador MSX bare-metal para Raspberry Pi 3B+

Emulador de **MSX1, MSX2, MSX2+ e MSX turbo R** rodando direto no Raspberry Pi 3B+,
**sem sistema operacional**, com tela HDMI 480x320, teclado USB (mouse opcional) e
todos os arquivos (ROMs, BIOS, discos, HDs) lidos da pasta `/msxpi` do **próprio cartão SD**
(ou, se o cartão não tiver essa pasta, de um pendrive exFAT/FAT32).

O núcleo de emulação é o **openMSX** (código-fonte oficial, sem reescrever a emulação):
Z80/R800, V9918/TMS9918, V9938, V9958, V9990 (GFX9000/Video9000), PSG, SCC/SCC+,
FM-PAC/MSX-MUSIC, MSX-AUDIO, MoonSound, turbo R PCM, controladoras de disco
(Philips, Sony, Panasonic, Toshiba, National, etc.), **IDE Sunrise**, **Nextor**,
mappers de megaROM, cassete e muito mais. O que o openMSX emula, o MSXPi emula.

Na mesma imagem vem também o **TIC-80** (computador de fantasia, versão 1.4.1): ao ligar, um menu
pergunta qual dos dois abrir.

A base bare-metal é o **Circle** (via *circle-stdlib*: newlib + libstdc++), em 64 bits.

![Tela inicial do MSXPi: logos do MSX e do Raspberry Pi, "MSX Emulator / Raspberry Pi", a máquina sendo ligada e os logos do openMSX e das gerações do MSX](docs/tela-inicial.png)

*Tela inicial ao ligar o Pi (aqui com a máquina padrão, C-BIOS).*

---

## 1. Como montar

### Cartão SD (boot)

**Jeito rápido:** baixe o `MSXPi-…-cartao-SD.zip` da página de
[Releases](https://github.com/edugouget/Raspi-BM-MSX/releases) e descompacte na raiz de um cartão
FAT32 (MBR). Já vem com o firmware do Pi, o do Wi-Fi e o C-BIOS. O resto desta seção é para quem
compila.

Formate um cartão micro SD com tabela de partições **MBR (DOS)** e uma partição **FAT32**
(o Pi 3B+ **não** dá boot com GPT nem exFAT) e copie o conteúdo da pasta `sdcard/` para a raiz:

| arquivo        | origem                                                    |
|----------------|-----------------------------------------------------------|
| `kernel8.img`  | gerado por `make` (o emulador inteiro, ~8 MB)              |
| `config.txt`   | `boot/config.txt` (64 bits + modo HDMI 480x320)            |
| `cmdline.txt`  | `boot/cmdline.txt`                                         |
| `bootcode.bin`, `start.elf`, `fixup.dat` | firmware do Raspberry Pi (ver abaixo) |

O firmware não vem incluído. Baixe com
`make -C ext/circle-stdlib/libs/circle/boot firmware` ou copie de
<https://github.com/raspberrypi/firmware/tree/master/boot>, depois rode `make sdcard`.

O `config.txt` usa o modo `hdmi_cvt=480 320 60 6 0 0 0`, que é o das telas HDMI de 3,5"
comuns. Se a sua tela usar outra resolução, mude o `hdmi_cvt` e os `framebuffer_*`
(e, se quiser, `width=`/`height=` no `cmdline.txt`): a imagem é escalada para qualquer tamanho.

### Arquivos dos emuladores (pastas /msxpi e /tic80)

`make sdcard` já inclui a pasta `msxpi` em `sdcard/`: copie tudo para a **raiz** do cartão
SD (FAT32). O MSXPi usa o `/msxpi` do cartão; só quando ele não existe é que procura um
pendrive (exFAT/FAT32) com essa pasta (`make pendrive` gera só a pasta, em `pendrive/msxpi`).

```
/msxpi/msxpi.ini          configuração (máquina, extensões, mídias, teclado, áudio)
/msxpi/share/machines     definições das máquinas do openMSX (~240 modelos)
/msxpi/share/extensions   definições de cartuchos/interfaces (IDE, Nextor, FDC, V9990...)
/msxpi/share/systemroms   >>> coloque aqui as ROMs de sistema (BIOS, SubROM, DiskROM...) <<<
/msxpi/share/softwaredb.xml  banco de dados de megaROMs (detecção automática do mapper)
/msxpi/user               dados gravados pelo emulador (SRAM, CMOS, configurações)
/msxpi/roms               seus cartuchos (.rom, .mx1, .mx2, .zip, .gz)
/msxpi/disks              disquetes (.dsk, .di1, .di2, .xsa, .dmk)
/msxpi/hd                 imagens de HD para IDE Sunrise / Nextor (.dsk, .img, .hdd)
/msxpi/tapes              fitas (.cas, .wav)
/msxpi/firmware           firmware do Wi-Fi do Pi 3B+ (BCM43455; usado só com network=wifi)
/tic80                    cartuchos (.tic) e configuração do TIC-80, separados do MSX
```

Sem ROM nenhuma, o MSXPi já liga com o **C-BIOS** (BIOS livre que vem com o openMSX; máquinas
`C-BIOS_*`, padrão `C-BIOS_MSX2+_BR`): roda cartuchos `.rom`, mas não tem MSX-BASIC nem disco do
MSX-DOS 2. Para as máquinas reais, use as ROMs originais.

As **ROMs de sistema não são distribuídas** (direitos autorais): copie as suas para
`/msxpi/share/systemroms`. O openMSX reconhece cada uma pelo **SHA1**, o nome do arquivo
não importa. Para IDE Sunrise e Nextor, coloque também a ROM da Sunrise IDE e/ou a ROM
do Nextor (`Nextor-2.1.x.SunriseIDE.ROM`).

**ROMs do blueMSX (ou de outra fonte):** o conversor identifica cada arquivo pelo SHA1 e o
copia para `share/systemroms` com o nome do openMSX (as imagens `.dsk` vão para `disks/`):

```
python3 tools/bluemsx2msxpi.py /media/PENDRIVE/msxpi /caminho/das/roms/FS-A1WSX
```

Dumps diferentes dos catalogados pelo openMSX podem ser aceitos acrescentando o SHA1 numa
cópia da máquina em `port/share-overlay/machines/` (já feito para a ROM de disco do
FS-A1WSX do blueMSX); `make pendrive` aplica essas correções.

O MSXPi usa primeiro a pasta `/msxpi` do cartão SD; o pendrive é só a alternativa.

### Ligações

* HDMI: tela 480x320.
* USB: teclado (obrigatório), mouse (opcional), pendrive. Pode ser ligado e desligado com o
  emulador rodando (o pendrive precisa estar presente no boot).
* Áudio: HDMI e P2 de 3,5 mm ao mesmo tempo (`audio=both`, padrão), só P2 (`audio=pwm`),
  só HDMI (`audio=hdmi`) ou sem som (`audio=none`). Se o monitor não tiver som pelo HDMI,
  o `both` usa só o P2. **F12 > Opções > Testar o som** toca uma escala e diz quais
  saídas estão tocando.
* GFX9000/V9990: o Pi tem uma saída só, então a imagem troca sozinha para o GFX9000
  quando o programa liga a tela do V9990 e volta para o MSX quando ela desliga
  (`videosource=auto`, padrão; ou `msx`/`gfx9000` fixos, em F12 > Opções). Para testar:
  ligue a extensão `gfx9000`, ponha o disco `disks/gfx9000-teste.dsk` (gerado em
  `tools/gfx9000-teste/`) e rode `RUN"GFXTEST.BAS"`: aparecem barras coloridas e as
  256 cores; uma tecla volta para o BASIC.
* Serial (opcional, para depuração): GPIO14/15 a 115200 bps mostram o log.

### Problemas com a tela

* **Tela azul/preta desde o início, sem o quadrado arco-íris:** o firmware do Pi não está
  mandando um sinal que a tela aceite (o azul costuma ser o "sem sinal" do próprio LCD).
  O arco-íris aparece *antes* do `kernel8.img`, então o problema é cartão ou modo HDMI:
  1. Confira o cartão: tabela **MBR** (não GPT), partição FAT32 e os arquivos **na raiz**.
     No Linux: `lsblk -o NAME,PTTYPE,FSTYPE` deve mostrar `dos` e `vfat`.
  2. O `config.txt` padrão usa o modo que a tela informa (EDID). Se não funcionar, renomeie
     um destes para `config.txt` e teste, nesta ordem: `config-480x320.txt` (modo forçado
     das telas Waveshare/MPI3508), `config-640x480.txt`, `config-800x480.txt`,
     `config-safe.txt`.
  3. Não ponha comentários no fim de uma linha do `config.txt`: o firmware não aceita.
* **LED verde (ACT):** 3 piscadas logo após o arco-íris = o MSXPi começou a rodar. Se a
  inicialização falhar, o LED repete um código: 1 piscada = interrupções/serial,
  2 = timer/log, 3 = framebuffer (vídeo), 4 = USB.

---

## 2. Uso

Depois da tela inicial aparece o menu **Choose the emulator**:

| tecla | ação |
|---|---|
| **1** | openMSX (o MSX) |
| **2** | TIC-80 |
| setas + **Enter** | o mesmo, pela lista |
| **F10** | desliga (espere "It is now safe to turn off the power") |

Para abrir sempre o mesmo, sem perguntar, ponha `emulator=openmsx` ou `emulator=tic80` no `msxpi.ini`
(padrão: `emulator=menu`). Do MSX volta-se à escolha pelo menu F12 → **Reiniciar**; do TIC-80, com o
comando `exit` ou **Ctrl+Q**.

Ao ligar, aparecem os logos e "MSX Emulator / Raspberry Pi / Starting …" (no rodapé, em amarelo, o passo atual da
inicialização). Escolhido o openMSX, o MSX inicia com a máquina do
`msxpi.ini` (padrão: **C-BIOS_MSX2+_BR**, que liga sem ROMs; com as suas ROMs, escolha por exemplo a
**Panasonic FS-A1WSX**, MSX2+ com drive e MSX-MUSIC). **F12** (configurável com `menukey=`) abre o menu:

| item | ação |
|------|------|
| Voltar ao MSX | fecha o menu |
| Máquina | troca o modelo (MSX1/2/2+/turbo R); digite uma letra para pular na lista |
| Extensões | liga/desliga `ide`, `SunriseIDE_Nextor`, `gfx9000`, `fmpac`, `scc`, interfaces de disco… |
| Cartucho A/B | escolhe uma ROM em `/msxpi/roms` ou ejeta |
| Disco A/B | escolhe uma imagem de disquete ou ejeta |
| HD IDE/Nextor | escolhe a imagem de HD (o MSX é desligado e religado) |
| Criar HD novo | cria uma imagem vazia em `/msxpi/hd` (32 MB a 4 GB) e a conecta como HD; depois, no MSX: `CALL FDISK` e Reset (Nextor). Precisa de uma extensão IDE conectada |
| Fita | escolhe uma fita |
| Reset, Pausa | |
| Opções | layout do teclado (ABNT2/US), saída de áudio, throttle, FPS |
| Salvar configuração atual como padrão | grava o `msxpi.ini` |
| Reiniciar / Desligar | ao desligar, espere "It is now safe to turn off the power" para cortar a energia |

Teclas no menu: **setas**, **PgUp/PgDn**, **Enter** escolhe, **Esc** ou **Backspace**
volta, letras pulam para o item. O mouse também funciona (botão direito = voltar).

Se a máquina não puder ser iniciada (por exemplo, faltando a ROM de sistema), o menu abre
mostrando o erro; escolha outra máquina e use **Salvar e reiniciar**.

### TIC-80

É o estúdio completo: console, editores de código, sprites, mapa, efeitos e música, e o **SURF**, que
lista e abre os jogos do [tic80.com](https://tic80.com) (com a rede ligada: `network=` no `msxpi.ini`).
Digite `help` no console; `demo` copia os exemplos, `load quest` e `run` abrem um deles, `surf` abre o
navegador de cartuchos.

* **Linguagens:** Lua, MoonScript, Fennel, JavaScript, Scheme, Squirrel, Wren, WebAssembly, Janet e Python
  (`new python`, por exemplo). Ficaram de fora Ruby, YueScript, MiniScript, Forth e Gravity.
* **Arquivos:** em `/tic80`, na raiz do cartão (na v0.2.0 era `/msxpi/tic80`; o MSXPi leva os arquivos
  antigos para lá ao abrir o TIC-80). Para levar cartuchos prontos, copie os `.tic` para lá pelo PC, pela
  página da rede ou pelo gerenciador de arquivos (menu F12 do MSX).
* **Teclado:** segue o `keyboard=` do `msxpi.ini` (ABNT2 ou US). A fonte do TIC-80 não tem acentos: letra
  acentuada vira a letra simples. Nos jogos: setas, **Z**, **X**, **A** e **S**. **Esc** alterna entre
  console e editor. O mouse USB funciona nos editores.
* **Tela:** a imagem de 240x136 ocupa a tela toda (3,5x em 848x480; 2x exatos em 480x320). A opção
  *integer scale* do próprio TIC-80 força múltiplos inteiros.
* **Não há** joystick USB, tela cheia/janela, FFT (captura de som) nem abrir páginas no navegador.

### Painel lateral (LEDs e FPS)

Em telas com 480 linhas ou mais (800x480, 1366x768, 1920x1080...), o framebuffer tem
480 linhas e a imagem do MSX é desenhada em **640x480, sem redução**: os modos de 512
colunas (`WIDTH 80`, SCREEN 6/7) ficam nítidos, pixel a pixel. Em telas menores
(480x320) o framebuffer tem 320 linhas e a imagem é reduzida para 480x320. A largura
acompanha a proporção do modo HDMI (por exemplo, 848x480 numa tela 16:9). Se a GPU
suavizar demais a ampliação, `scaling_kernel=8` no `config.txt` usa pixels
inteiros (sem filtro). A imagem do MSX ocupa 640 (ou 480) colunas e, na
faixa que sobra à direita (ou à esquerda; escolha em **Opções → Painel LEDs/FPS**, ou
`overlay=right|left|off` no `msxpi.ini`), fica um painel com o FPS e os LEDs do MSX.
Em telas 3:2 sem sobra, o painel cobre a borda lateral do MSX. Por isso o
`config.txt` não deve fixar `framebuffer_width/height`; para forçar uma largura, use
`width=` no `cmdline.txt`. LEDs:
**PWR**, **CAPS**, **KANA**, **PAUSA** (tecla Pause ou pausa do turbo R), **TURBO**
(turbo R), **DISCO** (drive de disquete) e **HD** (HD IDE/Nextor). O topo mostra a máquina;
a base, a RAM do MSX e os processadores de vídeo, com `>` no que está na tela. Mensagens do emulador (mídias
trocadas, avanço rápido, pausa, erros) aparecem por 3 s na borda de cima.

### Teclas especiais

| Tecla | Função |
|---|---|
| F12 | menu (configurável com `menukey=`) |
| Pause | pausa / continua |
| F9 | avanço rápido liga/desliga |
| F10 | console Tcl |
| Alt+F8 / Alt+F7 | salva / carrega o estado rápido (quicksave) |
| F1–F5 | F1–F5 do MSX (com Shift: F6–F10) |
| F7 / F8 | SELECT / STOP |
| Alt esquerdo / Alt direito | GRAPH / CODE (KANA nos japoneses) |
| Home, Insert, Delete | HOME, INS, DEL |

### Estados salvos (savestates)

No menu, **Salvar estado...** e **Carregar estado...** oferecem o estado rápido
(também em **Alt+F8 / Alt+F7**) e 8 slots. Os arquivos ficam em
`/msxpi/user/savestates/<nome>.oms` e guardam a máquina inteira (RAM, VRAM, CPU, som,
mídias). No console: `savestate nome` e `loadstate nome`.

Atenção com HD IDE: para salvar rápido, o MSXPi não calcula o hash da imagem do HD.
Se você gravar no HD depois de salvar um estado e depois carregar esse estado, o MSX
volta a uma época em que o HD era diferente, o que pode corromper o HD. Salve de novo
depois de gravar no HD, ou carregue só estados salvos com o HD no mesmo ponto.

### Cache do cartão SD

O openMSX lê e grava imagens de disco e HD de 512 em 512 bytes, e cada operação
pequena vira um comando ao cartão, que custa quase o mesmo que ler 16 KB. Por isso o
MSXPi tem um cache de 8 MB abaixo do FatFs. Ele lê o cartão em blocos de 16 KB e guarda
as gravações na RAM, gravando tudo junto 0,5 s depois da última gravação (no máximo
2 s), ao fechar um arquivo e antes de reiniciar ou desligar pelo menu.

Medido no QEMU, o cache reduziu os comandos enviados ao cartão de 13.891 para 251 no
boot, de 818 para 93 com o BASIC gravando num `.dsk`, e de 4.724 para menos de 30 num
`loadstate`.

- Para não perder gravações, espere uns 2 segundos depois de gravar algo no MSX antes
  de cortar a energia, ou desligue pelo menu.
- `sdstats` no console (F10) mostra quantas leituras e gravações o FatFs pediu, quantas
  foram ao cartão e a velocidade medida. `sdstats reset` zera os contadores.
- `sdcache off` desliga o cache na hora. `sdcache=off` no `msxpi.ini` desliga sempre.

O openMSX também passou a gravar o `.filecache` (SHA1 das ROMs) logo após procurar
as ROMs, e não só ao encerrar, o que no Pi nunca acontecia. Antes, toda partida relia
e recalculava o SHA1 de todas as ROMs de `systemroms`.

### Gerenciador de arquivos e editor de texto (sem PC)

**F12 > Gerenciador de arquivos e editor de texto...** abre um gerenciador em dois painéis,
no estilo Norton/Midnight Commander, fora do MSX (a emulação fica parada enquanto isso).
Também abre pelo console (F10) com `mc` (ou `edit pasta`); `edit msxpi.ini` abre direto o
editor. O item também aparece no menu de erro, para consertar um `msxpi.ini` ou XML de
máquina que impede o boot.

| tecla | função |
|-------|--------|
| Tab | troca de painel (Ctrl+U troca os painéis de lugar, Ctrl+O leva o outro para esta pasta) |
| Enter, Backspace | abre pasta ou arquivo / pasta acima |
| Insert ou Espaço, Ctrl+A | marca/desmarca (vários itens), marca todos |
| `+` `-` `*` | marca por padrão (`*.rom`), desmarca, inverte a marcação |
| letras | pulam para o nome |
| F1 | ajuda |
| F2 | informações: tamanho de pastas, data, atributos (liga somente leitura/oculto), espaço livre |
| F3 | ver o arquivo em texto ou hexadecimal (com busca) |
| F4, Shift+F4 | editar / arquivo novo |
| F5, Shift+F5 | copiar para o outro painel (arquivos e pastas inteiras; Esc cancela) / compactar num `.zip` |
| F6, Shift+F6 | mover (ou renomear) / renomear no lugar |
| F7 | nova pasta |
| F8 ou Delete | apagar (pastas com tudo dentro; pede confirmação, não há lixeira) |
| F9 | ordem: nome, extensão, tamanho, data |
| Ctrl+F | buscar arquivos pelo nome (`*` e `?`) nesta pasta e nas de dentro |
| Ctrl+G, Ctrl+D | ir para uma pasta / trocar de unidade (cartão SD ou pendrive) |
| Ctrl+H, Ctrl+R | mostrar arquivos ocultos / recarregar |
| F10 ou Esc | sair |

Enter numa **ROM** (.rom .mx1 .mx2) pergunta o slot e se reinicia o MSX; num **disquete**
(.dsk .di1 .di2 .dmk .xsa), o drive; numa **fita** (.cas .wav), coloca no gravador. Nos
arquivos de texto abre o editor; nos outros, o visualizador. Cópias mantêm a data original,
e uma cópia cancelada ou com erro não deixa arquivo pela metade.

**Imagens de disco (.dsk .di1 .di2 .img) abrem como pasta**: Enter e **E**, ou **F4**. Dentro
delas valem as mesmas teclas: copiar para dentro e para fora (até entre duas imagens, uma em
cada painel), editar, renomear, criar e apagar. Backspace na raiz fecha a imagem.

- Servem disquetes MSX-DOS (com ou sem tabela de formato no setor de boot) e HDs FAT12/FAT16;
  num HD com várias partições, o gerenciador pergunta qual abrir. `.dmk`, `.xsa` e jogos com
  formato próprio não abrem como pasta.
- Os nomes gravados viram 8.3 em maiúsculas, sem acentos (`Arquivo de Texto.txt` →
  `ARQUIV~1.TXT`), como o MSX-DOS exige.
- Se o disquete estiver no drive do MSX, sai enquanto está aberto e volta ao fechar. Um HD em
  uso pode ser só visto ou editado; para editar, o MSX é desligado e religa ao fechar.
- O editor grava os textos com um byte por caractere e fim de linha CRLF nos arquivos novos,
  e mantém o Ctrl+Z final. Os acentos do MSX usam outra tabela e aparecem trocados.

**Arquivos .zip**: Enter pergunta o que fazer.

- **E** (ou **F4**) abre como pasta: copiar, editar, renomear, criar e apagar. Ao sair com
  Backspace, se algo mudou, pergunta se grava. Também abre `.dsk` e `.zip` de dentro do `.zip`.
- **X** extrai para uma pasta. **Shift+F5** faz o contrário: compacta os itens marcados.
- **R**, **D** e **F** usam o primeiro arquivo do `.zip` no MSX como ROM, disquete ou fita, sem
  extrair (o disquete fica só para leitura).
- Não abre `.zip` com senha, dividido em partes ou zip64, nem arquivos internos acima de 256 MB.
- Aberto, o conteúdo fica em `/msxpi/user/zip1` (a 4), apagado ao fechar. Se a gravação falhar,
  as alterações são guardadas em `/msxpi/user/zip-recuperado-1`.

O editor de texto usa a tela inteira:

| tecla | função |
|-------|--------|
| setas, PgUp/PgDn, Home/End, Ctrl+Home/End | mover (Ctrl+setas: por palavra) |
| Shift + movimento, F4, Ctrl+A | selecionar |
| Ctrl+C / Ctrl+X / Ctrl+V | copiar / recortar / colar |
| Ctrl+K | recorta a linha (seguidas juntam várias linhas; Ctrl+V cola) |
| Ctrl+Z / Ctrl+Y | desfazer / refazer |
| Ctrl+F, F3 (ou Ctrl+G) | buscar (sem diferenciar maiúsculas), próxima |
| Ctrl+L | ir para a linha |
| Ctrl+S | salvar |
| Esc (ou Ctrl+Q) | sair (pergunta se quer salvar) |

No texto: marque com **Shift+setas** ou ligue a marcação com **F4** e use só as setas;
**Ctrl+C** copia, **Ctrl+X** recorta e **Ctrl+V** cola (também Ctrl+Insert, Shift+Delete
e Shift+Insert). Sem nada marcado, Ctrl+C/Ctrl+X pegam a linha inteira, que é colada
acima da linha atual. A área de transferência vale entre arquivos. **F1** mostra todas
as teclas.

Os acentos do teclado ABNT2 funcionam como no PC: ´ ` ~ ^ e
Shift+6 (¨) seguidos da letra (´ + c = ç; acento + espaço = o próprio sinal). O editor mantém a codificação (UTF-8 ou Latin-1), o fim de
linha (LF ou CRLF) e a indentação do arquivo, e grava num temporário antes de substituir o
original. Mudanças no `msxpi.ini` valem no próximo boot; num XML de máquina, ao trocar ou
religar a máquina.

### Rede e transferência de arquivos

O MSXPi pode ligar a **Ethernet** do Pi 3B+ ou o **Wi-Fi** e servir uma página web para
gerenciar os arquivos do cartão pelo PC ou celular: listar pastas, baixar, **enviar
(arrastar e soltar)**, renomear, apagar, criar pastas e **editar textos** no navegador.

1. **F12 > Rede (transferir arquivos pelo PC/celular)...**
2. Aperte **E** (Ethernet, com cabo) ou **W** (Wi-Fi).
3. No Wi-Fi aparece a **lista de redes encontradas** (sinal, canal, segurança; as já
   conhecidas primeiro). Escolha com as setas e Enter e digite a senha (**F2 mostra/esconde**
   o que foi digitado). **O** conecta numa rede oculta digitando o nome, **A** busca de novo
   e **D** esquece a senha salva de uma rede.
4. A senha é **conferida pelo roteador**: se estiver errada, a tela mostra "SENHA
   INCORRETA" e **P** pede de novo, sem reiniciar. Senha com menos de 8 caracteres nem é
   tentada.
5. Depois de conectar, a rede e a senha ficam salvas em `/msxpi/user/wifi-redes.txt`
   (só senhas que funcionaram). Com várias redes salvas, o Pi entra na que estiver ao
   alcance, preferindo a última usada.
6. **X** desliga o Wi-Fi (desconecta e para o rádio, sem reiniciar); **L** liga de novo
   entrando numa rede salva. **N** grava `network=off` para a rede não ligar no boot.
7. **S** grava `network=wifi` (ou `ethernet`) no `msxpi.ini`: a rede liga sozinha nos
   próximos boots, sem pedir senha.
8. A tela mostra o IP. No PC/celular, na mesma rede, abra `http://<IP>/` ou
   `http://msxpi.local/`.

Ou configure direto no `msxpi.ini` (a rede de `wifi_ssid` entra junto com as salvas):

```ini
network=wifi              # off (padrão), ethernet ou wifi
#wifi_ssid=MinhaRede      # opcional: as redes salvas pela tela já bastam
#wifi_password=minhasenha
wifi_country=BR
#ip=192.168.0.50          # IP fixo (sem estas linhas: DHCP)
#netmask=255.255.255.0
#gateway=192.168.0.1
#dns=192.168.0.1          # vale também com DHCP: é consultado primeiro
#download_url=https://servidor.com/msx/  # outro servidor para "Baixar da internet"
#web_password=segredo     # pede login na página (usuário msxpi)
```

* Com a tela de Rede aberta o MSX fica parado e a transferência é mais rápida. Com o MSX
  rodando a página continua funcionando, mais devagar (a rede usa o tempo ocioso entre
  quadros).
* O envio grava num arquivo temporário e só substitui o original no fim: uma conexão
  interrompida não deixa arquivo pela metade.
* Não altere pela rede um `.dsk`/HD que o MSX esteja usando no momento.
* A página **não tem senha** por padrão: use só em rede de confiança, ou defina
  `web_password`. As senhas do Wi-Fi ficam em texto no cartão
  (`/msxpi/user/wifi-redes.txt` e `/msxpi/user/wpa_supplicant.conf`).
* Redes só WPA3 e WEP não são suportadas (WPA2 e WPA2/WPA3 mistas funcionam).
* Se o Wi-Fi não ligar, o motivo fica em `/msxpi/user/wifi.log`.
* O Wi-Fi precisa dos arquivos de `/msxpi/firmware` (vêm no `make sdcard`, extraídos do
  pacote linux-firmware; licença em `LICENCE-firmware.txt`). Ligar o Wi-Fi leva alguns
  segundos (carrega o firmware no chip).
* Ethernet e Wi-Fi não funcionam juntos; trocar o tipo exige reiniciar o Pi.
* Pela linha de comando também funciona: `curl -T jogo.dsk http://msxpi.local/fs/msxpi/disks/jogo.dsk`
  envia e `curl -O http://msxpi.local/fs/msxpi/msxpi.ini` baixa.

### Baixar da internet (acervo File-Hunter)

**F12 > Baixar da internet (acervo File-Hunter)...**, ou `acervo` no console (F10), navega em
https://download.file-hunter.com/ e baixa para `/msxpi/download`. Precisa da rede ligada.

| tecla | função |
|-------|--------|
| Enter, Backspace | abre a pasta ou baixa o arquivo / pasta acima |
| Espaço, F5 | marca arquivos / baixa os marcados, um por vez |
| F7 | busca no acervo inteiro (todas as palavras); o índice, de 3,5 MB, é baixado só na primeira vez |
| F4 | no resultado da busca, abre a pasta do arquivo |
| F6 | lê a pasta de novo (na busca, atualiza o índice) |
| F8 | abre `/msxpi/download` no gerenciador de arquivos |
| F2 | troca o servidor (vazio volta ao File-Hunter) |
| Esc | cancela o download ou sai |

- Enter num arquivo já baixado oferece usá-lo no MSX (ROM, disquete ou fita).
- **Outro servidor**: qualquer endereço `http://` ou `https://` que mostre a lista de arquivos
  da pasta (Apache, nginx, Abyss...). Fica gravado no `msxpi.ini` como `download_url=`. A busca
  depende de um `allfiles.txt` na raiz do servidor.
- O File-Hunter bloqueia quem sobrecarrega o servidor: por isso é um download por vez e não há
  opção de baixar pastas inteiras.
- O certificado HTTPS é conferido com as autoridades da Mozilla embutidas no kernel
  (`port/mbedtls/cacert.pem`), mas a data de validade não. Se não for reconhecido, pergunta antes.
- **Rede com portal de acesso** (tela de login, como a do pfSense): o MSXPi percebe, pede usuário
  e senha e entra. Se quiser, salva o login em `/msxpi/user/portal.txt` (em texto, sem proteção) e
  entra sozinho da próxima vez. Para isso ele consulta `http://detectportal.firefox.com`, o mesmo
  teste que o Firefox faz. Páginas de login que dependem de JavaScript não funcionam: nesse caso,
  libere o MAC do Pi no roteador.
- Para achar o site, o Pi consulta o `dns=` do `msxpi.ini` (se houver), o DNS da rede, o
  roteador e, se nenhum responder, os públicos 1.1.1.1 e 8.8.8.8.
- Se o site não abrir, o passo a passo da conexão fica em `/msxpi/user/acervo.log`.

### Console Tcl

**F10** (ou **Console Tcl** no menu) abre o console do openMSX em tela cheia, com as
teclas de edição do bash:

* **Tab** completa nomes de comandos, settings (`set thr` + Tab), máquinas, extensões e
  arquivos; se houver várias opções, o segundo Tab lista todas em colunas.
* **Histórico** gravado em `/msxpi/user/console_history` (vale entre boots, até 1000
  comandos): setas cima/baixo, **Ctrl+R** busca para trás, `history` lista, `!!` repete o
  último, `!n` roda o número n, `!texto` o último que começa com texto, `history -c`
  apaga. Comandos começados com espaço não entram no histórico.
* Teclas seguradas repetem; acentos do ABNT2 funcionam.
* Ctrl+A/E início/fim, Ctrl+W apaga a palavra, Ctrl+U/K apagam até o início/fim e
  Ctrl+Y cola o que foi apagado, Ctrl+setas pulam palavras, Ctrl+C cancela a linha,
  Ctrl+L limpa a tela, Ctrl+D (linha vazia) sai.
* PgUp/PgDn rolam a saída, `clear` limpa, `mc` abre o gerenciador de arquivos, Esc/F10
  volta ao MSX.

Funcionam os comandos do openMSX (`reset`, `diska arquivo.dsk`, `set throttle off`,
`machine_info`, `debug`...) e os scripts Tcl do openMSX, que ficam em
`/msxpi/share/scripts` e são carregados por `/msxpi/share/init.tcl` na partida. Alguns
exemplos:

| Comando | O que faz |
|---|---|
| `help`, `help <comando>`, `about <palavra>` | ajuda e busca de comandos |
| `savestate [nome]`, `loadstate [nome]`, `list_savestates`, `delete_savestate nome` | estados salvos |
| `peek`/`poke`/`peek16`/`poke16`, `vpeek`/`vpoke` | lê/escreve memória e VRAM |
| `cpuregs`, `reg PC`, `disasm`, `slotmap`, `iomap` | depuração do Z80 e dos slots |
| `vdpregs`, `vdpreg`, `palette`, `get_screen`, `get_screen_mode` | VDP e tela de texto |
| `type "10 PRINT 1\r"`, `type_via_keybuf` | digita no MSX |
| `listing` | lista o programa BASIC na memória |
| `trainer <jogo>` | trapaças dos jogos conhecidos |
| `toggle mute`, `cycle_machine` | utilidades |

O interpretador Tcl é reduzido, feito para o MSXPi. Ele tem `set`, `expr`, `proc`,
`if`/`for`/`foreach`/`while`, `namespace`, `dict`, `array`, listas (`lsort`, `lsearch`,
`lmap`, `lassign`...), `string`, `regexp`/`regsub`, `format`/`scan`, `binary`, `clock`,
`file`, `glob`, `trace` e `apply`. Ficam de fora os scripts de OSD/GUI e o reverse, que o
port não tem, e o `screenshot` (o Pi não grava PNG).

### Teclado

O teclado do PC é mapeado **por posição** na matriz do MSX (padrão do openMSX), e o
layout `abnt2` (padrão) ou `us` define os caracteres gerados no modo de entrada por
caractere. Exemplos de configuração extra (no `msxpi.ini`):

```
command=set kbd_mapping_mode CHARACTER   # digita o caractere do PC (bom para BASIC)
command=set kbd_auto_toggle_code_kana_lock off
```

### Letras de drive com o Nextor

Quando o Nextor (IDE Sunrise) fica num slot anterior ao da controladora de disquete, como
na `Boosted_MSXturboR_with_IDE` (Nextor no slot 0-1 e disquete no 3-2), as partições do HD
ficam com as primeiras letras e os disquetes vêm depois. Com um HD de uma partição, o
**Disco A do menu é o drive C:** e o Disco B é o D:. Use `DIR C:`, `COPY ARQ.COM C:` etc.,
ou, no MSX-DOS2/Nextor, `ASSIGN A: C:` para acessar o disquete como A:.

### Memória dos turbo R e MSX-DOS2

Se você aumentar a RAM de uma máquina no XML dela (`<size>` do mapper), não passe de
**2048 KB** nas que bootam o MSX-DOS2 interno (FS-A1ST/FS-A1GT): com 4 MB o DOS2 trava
logo depois do logo. Com o Nextor (IDE Sunrise) conectado, 4 MB funcionam.

### Exemplos de `msxpi.ini`

MSX2 com IDE Sunrise e Nextor:
```
machine=Philips_NMS_8245
extensions=SunriseIDE_Nextor
hda=/msxpi/hd/nextor.dsk
```
turbo R com disquete:
```
machine=Panasonic_FS-A1GT
diska=/msxpi/disks/jogo.dsk
```
MSX2+ com GFX9000 (V9990) e FM-PAC:
```
machine=Panasonic_FS-A1WSX
extensions=gfx9000,fmpac
```

---

## 3. Compilar

Requisitos (Linux x86-64): `make`, `python3`, `rsync`, `g++` (só para o teste no PC).
O toolchain **Arm GNU 13.3 aarch64-none-elf** fica em `toolchain/` e o circle-stdlib em
`ext/circle-stdlib` (já configurado: `./configure -r 3 -p aarch64-none-elf- --kernel-max-size 96 -o USE_USB_FIQ=0`
e compilado com **exFAT ligado** em `addon/fatfs/ffconf.h`: `FF_FS_EXFAT 1`).

`ext/` e `toolchain/` não estão no repositório. Extraia o toolchain em `toolchain/` e rode
`tools/setup-ext.sh`: ele baixa o openMSX, o TIC-80 e o circle-stdlib nas versões certas, aplica as
alterações do MSXPi (`port/patches/ext/`) e compila o circle-stdlib.

```
make            # compila o núcleo openMSX (build/libopenmsx.a), LVGL e gera kernel8.img
make sdcard     # monta a pasta sdcard/
make pendrive   # monta a pasta pendrive/msxpi
make clean      # apaga objetos do kernel; make distclean apaga tudo
```

Com pouca memória (8 GB ou menos), use `make -j2`: com uma tarefa por núcleo o PC pode travar.

A primeira compilação do núcleo leva ~5 min (≈500 arquivos C++23); depois é incremental.

### Teste no PC

`make -f mk/host.mk` compila **o mesmo núcleo** (mesmos patches, mini-Tcl, shim SDL,
mini-zlib) para Linux, com uma plataforma falsa que grava quadros em `.ppm`:

```
build/hosttest <share> <user> <segundos> <prefixo-ppm> -machine <maquina> [args openMSX]
MSXPI_CMDS='ext gfx9000;;carta {/caminho/jogo.rom}' build/hosttest ...   # comandos extras
```

Resultados do teste feito com uma BIOS Z80 mínima escrita para isso (sem ROMs reais):
máquina carregada a partir do XML, ROM achada pelo SHA1, V9938 em SCREEN 5 com as 16
cores da paleta corretas, áudio gerado (~44 100 amostras/s), e os comandos do menu
(`machine`, `ext gfx9000` com V9990, `remove_extension`, `carta`, `reset`, `set pause`)
funcionando.

---

## 4. Arquitetura

```
 ┌──────────────── kernel8.img (AArch64, Circle) ────────────────┐
 │ src/main.cpp, kernel.cpp   boot, USB (teclado/mouse/pendrive), │
 │                             FatFs exFAT, framebuffer, som      │
 │ src/platform.cpp           msxpi_*: tempo, vídeo 320x240→480x320│
 │                             RGB565, fila de entrada (IRQ), áudio│
 │ src/emulator.cpp           Reactor do openMSX + laço runOnce()  │
 │ src/menu.cpp (LVGL 9.4)    menu F12                              │
 ├─────────────────────────────────────────────────────────────────┤
 │ build/libopenmsx.a  núcleo openMSX (upstream + port/overlay +    │
 │                     port/patches/apply.py)                      │
 │ port/sdlshim   SDL3 mínimo: eventos, teclas, áudio em fila       │
 │ port/minitcl   interpretador Tcl mínimo (API C do Tcl usada pelo │
 │                openMSX: objetos, listas, variáveis com trace,    │
 │                expr, proc, namespace, dict...)                   │
 │ port/minizlib  zlib mínima (inflate completo; deflate "stored")  │
 │ port/include   <mutex>/<condition_variable> por spinlock         │
 └─────────────────────────────────────────────────────────────────┘
```

* **Sem bibliotecas grandes extras**: SDL3, Tcl, zlib, OpenGL, FreeType e ImGui do openMSX
  foram trocados por substitutos pequenos escritos para o projeto; a interface usa o LVGL
  que já vem no Circle.
* **Vídeo**: o renderizador por software do openMSX (`SDLRasterizer`) gera quadros
  320x240 (linhas normalizadas); `PostProcessor` (versão sem GL em `port/overlay`) entrega
  as linhas a `msxpi_video_present`, que escala para 480x320 com interpolação (x1,5 / x4/3)
  e converte para RGB565 direto no framebuffer.
* **Áudio**: o mixer do openMSX empurra amostras float estéreo; o shim SDL as coloca na
  fila do `CPWMSoundBaseDevice`/`CHDMISoundBaseDevice` do Circle (300 ms).
  O controle de velocidade do openMSX usa o tamanho da fila (sincronismo pelo áudio).
* **Entrada**: os relatórios HID do teclado (interrupção USB) viram eventos de tecla com
  scancode USB = scancode SDL, numa fila sem travas; o shim gera os eventos SDL e o texto.
* **Arquivos**: o newlib do circle-stdlib mapeia `open/stat/opendir` para o FatFs; o
  drive atual é `USB:`, por isso caminhos como `/msxpi/share` funcionam direto.
* **Pilha**: o openMSX roda numa pilha própria de 8 MB.

### O que ficou de fora (nesta versão)

* Console/OSD do openMSX, GUI ImGui, scripts Tcl de `share/scripts` (o mini-Tcl não
  executa `init.tcl` completo; aparece só um aviso no log).
* Dispositivos de rede **do MSX** (UnapiNet, SMX-WiFi, GR8NET-net), MIDI/RS232 do host,
  Laserdisc. (A rede do Pi serve só para transferir arquivos; veja "Rede e transferência".)
* Captura de tela em PNG, joystick USB (pode ser adicionado no shim), save states
  comprimidos são gravados sem compressão (deflate "stored"), mas abrem normalmente.
* A emulação roda em **um núcleo** da CPU (os outros três ficam livres). Modelos pesados
  (turbo R + V9990 + MoonSound) podem não atingir 100% de velocidade no Pi 3B+.

### Arquivos do port

| caminho | conteúdo |
|---------|----------|
| `port/overlay/` | arquivos que substituem os do openMSX (vídeo sem GL, stubs de ImGui/atalhos) |
| `port/patches/apply.py` | alterações pontuais (cada trecho tem que existir exatamente 1 vez) |
| `port/generated/` | cabeçalhos que o build do openMSX geraria (componentes, versão) |
| `mk/openmsx.mk` | seleção de fontes e compilação da `libopenmsx.a` |
| `mk/tic80.mk`, `port/tic80/` | compilação da `libtic80.a` (os símbolos internos ficam escondidos, para não colidir) |
| `src/ticport.cpp` | TIC-80 sobre o Circle: vídeo, som, teclado, mouse e rede |
| `src/launcher.cpp` | menu de escolha do emulador |
| `mk/host.mk`, `tools/hosttest/` | teste do núcleo no PC |
| `boot/` | `config.txt`, `cmdline.txt`, `msxpi.ini` de exemplo |
| `boot/wifi-firmware/` | firmware do Wi-Fi do Pi 3B+ (vai para `/msxpi/firmware`) |
| `src/editor.cpp`, `src/textscreen.cpp` | editor de texto local e tela de texto |
| `src/acervo.cpp`, `src/http.cpp` | navegador de downloads e cliente HTTP/HTTPS |
| `src/zipfile.cpp`, `src/dskimage.cpp` | `.zip` e imagens de disco no gerenciador de arquivos |
| `port/mbedtls/`, `mk/mbedtls.mk` | configuração e compilação do mbedTLS (HTTPS) |
| `src/network.cpp`, `src/webpage.inc` | rede (Ethernet/Wi-Fi), servidor web e página de arquivos |

Licenças: openMSX (GPL-2.0), [TIC-80](https://github.com/nesbox/TIC-80) (MIT, © Vadim Grigoruk e colaboradores;
as linguagens embutidas têm licenças livres próprias, em `ext/tic80/vendor`), Circle e circle-stdlib (GPL-3.0), LVGL (MIT), FatFs (BSD),
mbedTLS (Apache-2.0 ou GPL-2.0+), certificados da Mozilla (MPL-2.0), C-BIOS (BSD),
firmware do Raspberry Pi e do Wi-Fi (licenças da Broadcom/Cypress, que permitem redistribuir).
O MSXPi, que linka tudo num único binário, segue a **GPL-3.0**.

### Créditos dos logos

| Logo | Autoria | Origem |
|---|---|---|
| MSX | marca dos detentores do MSX; autor do desenho não informado na fonte | [Wikimedia Commons](https://commons.wikimedia.org/wiki/File:MSX-Logo.svg) |
| Raspberry Pi | Raspberry Pi Ltd (marca registrada); versão SVG por DarkSTALKER | [Wikipédia em inglês](https://en.wikipedia.org/wiki/File:Raspberry_Pi_Logo.svg) |
| openMSX (pinguim e nome) | openMSX Team | [código do openMSX](https://github.com/openMSX/openMSX/tree/master/share/icons) e [openmsx.org](https://openmsx.org/) |
| MSX, MSX2, MSX2+ e MSX turbo R | marcas dos detentores do MSX | imagem sem fonte identificada |

Os logos pertencem aos seus donos e aparecem só para identificar os projetos e padrões citados. Os do
MSX e do Raspberry Pi não são cobertos pela GPL deste projeto. O MSXPi não é oficial nem tem ligação
com a Raspberry Pi Ltd, com o openMSX Team ou com os detentores do MSX. Se você souber a origem da
imagem sem fonte, ou for dono de um dos logos e quiser uma correção ou a retirada, abra uma issue.
Detalhes em [port/logos/LEIAME.md](port/logos/LEIAME.md).
