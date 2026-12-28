# Metroid Fusion 3DS

[English](README.md) · **Português (Brasil)**

Port nativo de **Metroid Fusion** (Game Boy Advance) para Nintendo 3DS. Não é um emulador: é o código do próprio jogo,
compilado para o console, com a tela de cima inteira, uma tela de toque no estilo do jogo, estados salvos e os textos em
português do Brasil.

É um fork de [kalasyan/metroid-fs-recomp](https://github.com/kalasyan/metroid-fs-recomp), feito a partir da decompilação
[metroidret/mf](https://github.com/metroidret/mf), com o desenho por GPU de
[tinaut1986/mzm](https://github.com/tinaut1986/mzm).

**A ROM não vem junto.** Você precisa da sua própria cópia de Metroid Fusion (EUA).

<p align="center">
  <img src="docs/screenshots/pt-play-map.png" width="270" alt="Samus atirando no Setor 1, com o mapa do setor e os SPOILERS ligados na tela de baixo">
  <img src="docs/screenshots/pt-play-samus.png" width="270" alt="Setor 4 na tela de cima, com os equipamentos da Samus na tela de baixo">
  <img src="docs/screenshots/pt-talk.png" width="270" alt="Conversa com o computador, em português">
</p>

| ![Estados salvos](docs/screenshots/pt-states.png) | ![Itens de cada área](docs/screenshots/pt-items.png) | ![Menu](docs/screenshots/pt-menu.png) |
|:---:|:---:|:---:|
| Estados salvos | Itens de cada área | Menu |

<sub>Imagens geradas no emulador Azahar, em 2x. Não são fotos de um console.</sub>

## Duas versões

| | Normal | Old |
|---|---|---|
| Para | New 3DS, New 3DS XL, New 2DS XL | Old 3DS, 3DS XL, 2DS (roda também num New) |
| CPU | modo de 804 MHz | 268 MHz, como o console original |
| Saves, estados e configurações | os mesmos arquivos nas duas versões | |

No menu HOME elas são dois apps separados, então uma não substitui a outra.

## O que este port traz

- **Tela inteira:** a vista de cima mostra mais da sala dos dois lados. Também dá para usar a imagem normal ou a
  original 1:1.
- **Mapa ao vivo na tela de baixo:** arraste para mover, dois toques dão zoom e as setas mostram os outros setores. Um
  botão mostra o objetivo.
- **SPOILERS** (opcional, MENU > JOGO): mostra a área inteira e onde está cada tanque que falta.
- **Mísseis e power bombs** ligam e desligam por toque, sem segurar o R.
- **Página SAMUS** com os equipamentos e **página ITENS** com os tanques de cada área, pegos e no total.
- **Estados salvos,** cada um com uma imagem.
- **Português do Brasil** em todos os textos, também na tela de toque, ou o inglês original (MENU > JOGO).
- **Pular a história** de um jogo novo com START.
- **HUD** em cima, como no original, ou só na tela de baixo.

## Instalar

Precisa de um 3DS com custom firmware (Luma3DS).

**Pela câmera:** no FBI, abra Remote Install > Scan QR Code e aponte para o código do seu console. Ele baixa e instala a
versão mais recente.

| New 3DS / New 2DS | Old 3DS / 3DS XL / 2DS |
| :---: | :---: |
| <img src="docs/qr/new.png" width="220" alt="QR code da versão New"> | <img src="docs/qr/old.png" width="220" alt="QR code da versão Old"> |

1. Instale o `.cia` do seu console com o FBI, ou copie o `.3dsx` para `sdmc:/3ds/` e abra pelo Homebrew Launcher.
2. Copie a sua ROM para o cartão SD, com este nome:

   ```
   sdmc:/3ds/MetroidFusion3DS/mf_us.gba
   ```

   Só a versão dos **EUA** é aceita. O SHA-1 dela é `ca33f4348c2c05dd330d37b97e2c5a69531dfe87`.
3. O som precisa do firmware DSP do console em `sdmc:/3ds/dspfirm.cdc`. Sem ele, o jogo roda sem som.

O save (`mf.sav`), os estados e as configurações ficam na mesma pasta da ROM. O `mf.sav` tem o formato do cartucho, o
mesmo dos emuladores.

## Controles

- **Direcional ou Circle Pad:** mover.
- **A / B:** pular e atirar. MENU > CONTROLES troca os dois.
- **R (ou ZR):** segure para usar mísseis ou power bombs. MENU > CONTROLES faz o botão ligar e desligar.
- **L (ou ZL):** mirar na diagonal.
- **START:** pausa. Na história de um jogo novo, oferece pular.
- **Tela de toque:** MAPA, SAMUS e MENU.

## Limites conhecidos

- A **versão Old ainda não foi testada num Old 3DS**, só num New 2DS XL a 268 MHz. Isso é uma aproximação: relatos de
  quem tem um Old 3DS são bem-vindos.
- Conversas, menus e a história não têm imagem além da largura do GBA, então são esticados um pouco para preencher a
  tela.
- É um projeto de fã, **sem ligação com a Nintendo** e sem o apoio dela.

## Compilar

Com o [devkitPro](https://devkitpro.org/wiki/Getting_Started) e o grupo `3ds-dev`:

```sh
cd platform/3ds
make -j                    # versão normal, .3dsx
make -j FORCE_OLD3DS=1     # versão Old, .3dsx
make -j cia                # .cia (Linux x86-64)
```

Nenhuma ROM é necessária para compilar, e nenhuma pode entrar no repositório. O
[.github/workflows/3ds.yml](.github/workflows/3ds.yml) gera as duas versões a cada push, e uma tag `vX.Y.Z` publica uma
Release. O último número da versão pode ser no máximo 15 (limite do `.cia`).

O código do 3DS fica em `platform/3ds`. Os testes estão em [docs/PORT.md](docs/PORT.md), e o README do projeto original
em [docs/README-upstream.md](docs/README-upstream.md).

**Aviso sobre IA:** este port foi feito com a ajuda do Claude, da Anthropic, que escreveu a maior parte do código, sob a
direção e com os testes de Nerqs. O projeto original informa o mesmo sobre o próprio código.

## Créditos e licenças

- [Nerqs](https://github.com/Nerqs): este port (a tela de baixo, a tela inteira, os estados, a versão Old, a tradução).
- [kalasyan](https://github.com/kalasyan/metroid-fs-recomp): o port nativo em que este se baseia (GPL-3.0).
- [metroidret](https://github.com/metroidret/mf): a decompilação do jogo (MIT).
- [tinaut1986](https://github.com/tinaut1986/mzm): o desenho por GPU no 3DS, do port de Zero Mission (GPL-3.0).
- [Project Picori](https://github.com/999sian/tmc): o desenho por software.

O port está sob a [GPL-3.0](port/LICENSE); as partes da decompilação, sob a [licença MIT](LICENSE). Metroid Fusion é
© Nintendo. Este repositório não contém a ROM.
