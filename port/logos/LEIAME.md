# Logos da tela inicial: origem e créditos

- `MSX-Logo.svg`: Wikimedia Commons, marcado lá como domínio público e com autor desconhecido.
  MSX é marca de seus detentores.
  https://commons.wikimedia.org/wiki/File:MSX-Logo.svg
- `Raspberry_Pi_Logo.svg`: logo da **Raspberry Pi Ltd**, marca registrada, sem licença livre (a Wikipédia
  o usa como "fair use"). Convertido para SVG por DarkSTALKER a partir do site raspberrypi.org.
  https://en.wikipedia.org/wiki/File:Raspberry_Pi_Logo.svg
- `openMSX-pinguim.png`: **openMSX Team**, do código do openMSX (`share/icons/openMSX-logo-256.png`), GPL.
  https://github.com/openMSX/openMSX/tree/master/share/icons
- `openMSX-site.png`: **openMSX Team**, topo do site https://openmsx.org/; só o texto "openMSX" é usado.
- `MSX-geracoes.png`: MSX, MSX2, MSX2+ e MSX turbo R, marcas dos detentores do MSX. Fonte da imagem
  não identificada. Só a fileira de baixo é usada.

Alterações feitas para a tela: redução de tamanho, fundo preto e, nos logos do MSX, letras em branco.

Os logos do MSX e do Raspberry Pi não são cobertos pela GPL deste projeto. O MSXPi não é oficial nem tem
ligação com a Raspberry Pi Ltd, com o openMSX Team ou com os detentores do MSX.

`python3 tools/make-logos.py` gera `src/logos.inc` a partir destes arquivos.
