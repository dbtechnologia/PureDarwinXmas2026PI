# Auditoria: Raspberry Pi 2B v1.2, 3B e 3B+

Data: 28-12-2026. Base: PureDarwin `bc192982` (XNU 12377.121.6, Darwin 25.5), U-Boot v2026.10, firmware `9e4cd259`.

Cada linha traz o problema, a solução e a referência. O estado usa quatro níveis, que não se substituem:

- **Placa**: visto no Pi 3B+ físico.
- **Emulador**: passou em `tools/qemu_boot_test.py`.
- **Compila**: está na imagem, sem teste de execução.
- **Fora**: não está na imagem.

Só o Pi 3B+ foi testado fisicamente. O Pi 2B v1.2 e o Pi 3B têm apenas evidência de emulador, com o DTB de cada um.

## 1. Tela e partida

| Problema | Solução | Referência | Estado |
|---|---|---|---|
| O firmware mostra um quadrado de arco-íris | `disable_splash=1` | [config.txt, boot options](https://github.com/raspberrypi/documentation/tree/master/documentation/asciidoc/computers/config_txt) | Compila: só a placa executa o `start.elf` |
| O U-Boot mostra o próprio logotipo | Sete listras em tela cheia, depois o Hexley (`patches/u-boot-boot-screen.patch`) | U-Boot `drivers/video/video-uclass.c` | Emulador |
| Vermelho e azul trocados | O framebuffer do VideoCore é pedido em BGR | [interface de propriedades do mailbox](https://github.com/raspberrypi/firmware/wiki/Mailbox-property-interface) | Emulador |
| Faltava saber o que está rodando | Cabeçalho fixo com dados de `uname -a` e do boot. U-Boot e XNU usam o mesmo desenho; o log rola abaixo dele | XNU `osfmk/console/video_console.c`, U-Boot `vidconsole-uclass.c` | Emulador |
| Texto colado nas bordas | Margem de 32 pixels nos dois consoles; `ws_col` e `ws_row` do terminal acompanham | XNU `bsd/dev/arm/km.c` | Emulador |

O cabeçalho exige 1024x600 e 32 bits por pixel. Abaixo disso o Hexley fica centralizado e o console usa a tela inteira. `pdheader=0` nos boot-args desliga o cabeçalho no XNU.

## 2. Detecção do modelo

Não há imagem por placa nem escolha manual. A cadeia é esta:

1. O `start.elf` lê o código de revisão e carrega o DTB da placa ([códigos de revisão](https://github.com/raspberrypi/documentation/blob/master/documentation/asciidoc/computers/raspberry-pi/revision-codes.adoc)).
2. O U-Boot repassa esse DTB ao loader por `${fdt_addr}`, sem usar o seu próprio.
3. O `xnu-loader` importa os nós ligados (`status` ausente ou `okay`) para a árvore do XNU.
4. O IOKit escolhe os drivers por `compatible` (barramento do SoC) e por VID/PID (USB).

| Diferença | Pi 2B v1.2 | Pi 3B | Pi 3B+ | Como é resolvida |
|---|---|---|---|---|
| Ethernet | LAN9514, `0424:ec00` | LAN9514, `0424:ec00` | LAN7515, `0424:7800` | Personality USB por VID/PID |
| Segundo canal de áudio | GPIO45 | GPIO41 | GPIO41 | `compatible` da raiz do DTB |
| Rádio | não tem | BCM43430 | BCM43455 | Nó do DTB e número do chip lido no SDIO; driver fora da imagem |

O Pi 2B v1.0 e v1.1 usam BCM2836, de 32 bits, e não podem executar este kernel.

## 3. USB, teclado e mouse

| Problema | Solução | Referência | Estado |
|---|---|---|---|
| **Login aparece e nada responde.** O chip de rede respondia NAK a cada leitura vazia (`BIR` ligado), e o driver desabilitava o canal à força a cada 4 ms. Esse desligamento repetido pode travar o DWC2 inteiro, com teclado e mouse juntos | A leitura de rede fica estacionada em um canal, sem ser cancelada, e o chip devolve um pacote vazio (`BIR` desligado) | [U-Boot `af15946aa081`](https://src.whiteboxsystems.nl/Whitebox/u-boot/commit/af15946aa081dbcd0bec7d507a2b2db4e6b6cda5) descreve o travamento; Linux `dwc2/hcd.c` deixa o bulk IN no canal | Emulador. **Causa provável, não confirmada na placa** |
| Rajada configurada para o tamanho errado de pacote | `BURST_CAP` calculado pela velocidade do dispositivo | FreeBSD `if_muge.c`, Linux `lan78xx.c` e `smsc95xx.c` | Emulador |
| O LAN9514 usava um caminho próprio, construído por dentro do DWC2 | Virou driver IOKit comum, igual ao LAN7800 | `IOUSBDevice` do PureDarwin | Emulador |
| Duas pontes para o IOUSBFamily no repositório | `BCM2837USBHostController` e `SMSC9514USBTransport`, sem uso, removidos | Contrato síncrono de `IOUSBController` no upstream | Compila |
| Pendrive nunca testado | `IOUSBMassStorageClass` já vem no IOUSBFamily; o teste lê um pendrive inteiro e confere a soma | PureDarwin `IOUSBFamily` | Emulador |

Limite conhecido: dispositivos ligados depois do boot não são detectados (seção 9.5).

## 4. Kernel e IOKit

| Problema | Solução | Referência | Estado |
|---|---|---|---|
| **Todos os drivers eram compilados sem otimização.** O CMake dos kexts não define tipo de build e não passava nenhum `-O`; o kernel ao lado usa `-O2` | `-O2 -fno-strict-aliasing -fno-builtin -mno-implicit-float` nos kexts da imagem do Pi | XNU `cmake/MakeInc.def.in`, `CFLAGS_RELEASEARM64` | Emulador |
| O cartão SD ficava em 25 MHz | O driver pede o modo High Speed (CMD6) e passa a 50 MHz. Se uma leitura ou escrita falhar, volta a 25 MHz e tenta de novo | Linux `mmc_sd_switch_hs()` e `bcm2835-sdhost.c` | Emulador, que não simula a velocidade do cartão |
| Uma partida do emulador parou em `Ticket spinlock timeout`: o kernel desiste após 0,125 s de espera por um lock, e o computador do teste pode pausar uma CPU virtual por mais tempo que isso | `slto_us=4000000` nos boot-args: 2 s para esse tipo de lock. Um travamento real ainda gera panic | XNU `ml_init_lock_timeout()`, que já faz o mesmo na placa virtual do upstream (`vti`) | Emulador: 3 de 3 partidas com rede. A pausa da CPU é a causa provável, não comprovada |
| Cabeçalho precisava de dados dos drivers | `vc_boot_header_set()`, exportada só para kexts privados. Cartão, USB e rede informam a própria linha | `Private.arm64.exports` | Emulador |
| Tela de panic desenhada por cima do cabeçalho | O panic assume a tela inteira, com margens | `vc_panic_takeover()` | Compila |

Os defeitos 1 a 20, de boot, SMP, cartão e reinício, estão em [evidência de boot em QEMU](qemu-boot-evidence.md).

## 5. Tela preta antes do login

No primeiro boot físico a tela ficou preta, só com o ponteiro. No segundo apareceu o login.

O ponteiro prova que o compositor já estava ativo e que faltava a janela de login. No emulador esse intervalo existe sempre e é longo: a janela só aparece minutos depois do ponteiro. A amostragem do processador nesse período mostra três custos:

1. O driver do cartão em espera ativa, com cada leitura de registrador passando por código sem otimização. Tratado na seção 4, com `-O2` e 50 MHz.
2. O `dyld` carregando e ligando centenas de bibliotecas a cada programa, porque a imagem não tem cache compartilhado. O PureDarwin só monta esse cache em uma imagem x86 experimental (`imageWaylandCacheBuild`). **Não tratado.**
3. O papel de parede de 2560x1600 decodificado e desfocado antes do primeiro desenho (`LWFrosted`, em `loginwindow`). **Não tratado**: é código do PureDarwin.

O travamento de USB da seção 3 também atrasaria essa etapa. Não há registro do boot que falhou, portanto não dá para afirmar qual dos dois ocorreu na placa.

## 6. Áudio, vídeo e rádio

| Item | Situação | Solução ou motivo | Referência | Estado |
|---|---|---|---|---|
| Saída P2 | Os drivers PWM e DMA estavam fora da imagem, e o DTB do firmware traz o PWM desligado | Novo kext `BCM2837Audio`, sobre o IOAudioFamily; a cópia do DTB na imagem liga o nó `pwm@7e20c000` | DTS do Raspberry Pi (`pwm0_gpio40`, `pwm1_gpio41`, `pwm1_gpio45`); FreeBSD `bcm2835_audio.c` e `bcm2835_pwm.c` | Emulador, com registradores simulados: **som não foi ouvido** |
| Servidor de som | Havia um segundo `coreaudiod` em `coreaudio/`, fora da imagem | Diretório removido; vale o do PureDarwin | `src/Userspace/Daemons/coreaudiod` | Emulador |
| Som pelo HDMI | Não entregue | Seção 9.3 | Linux `bcm2835-audio` | Fora |
| Aceleração gráfica (V3D) | Não entregue | Seção 9.6 | Linux `drm/vc4` | Fora |
| Wi-Fi (3B e 3B+) | Não entregue | Seção 9.1. A versão anterior desta tabela dizia que faltava driver para o 3B+; estava errado | Linux `brcmfmac` | Fora |
| Bluetooth (3B e 3B+) | Não entregue | Seção 9.2 | Linux `btbcm` e `hci_bcm` | Fora |

## 7. AppKit e área de trabalho

A área de trabalho é a do PureDarwin: compositor `neuswc`, AppKit, Dock, Finder, Terminal e Ajustes. Este repositório não substitui nenhuma parte dela, como manda o contrato do projeto. O perfil do Pi usa composição pela CPU, o mesmo caminho do pacote Tegra X1 do upstream.

## 8. Resultados desta versão

Tudo nesta seção veio do emulador (`raspi3b` do QEMU) com o DTB de cada placa. Nada aqui foi visto no hardware.

| Teste | 3B+ | 3B | 2B v1.2 |
|---|---|---|---|
| Partida, login no console, gravação que sobrevive ao reinício, leitura de um pendrive inteiro | passa | passa | passa |
| Rede: DHCP e ping | passa (LAN7800) | não rodado | passa (LAN9514) |
| Desktop: login gráfico, mouse, teclado com a rede ativa, servidor de som | passa (LAN7800) | passa (LAN9514) | não rodado |

A CI repete todos os testes da tabela na imagem publicada.

| Tempo no emulador | Drivers sem otimização | Drivers com `-O2` |
|---|---|---|
| Do shell até a janela de login | 238 s | 213 a 217 s |
| Da senha até o desktop | 61 s | 50 a 56 s |

O emulador traduz cada instrução, por isso esses tempos não preveem os da placa. A tela preta ficou mais curta, mas não foi eliminada: os itens 2 e 3 da seção 5 continuam abertos.

Som: o driver iniciou com registradores simulados e o `coreaudiod` ficou ativo. Nenhum som foi ouvido.

## 9. O que falta para a imagem completa

Nenhuma imagem nova vai para teste antes de as partes 9.1 a 9.5 estarem ligadas de ponta a ponta. O emulador não tem rádio nem VideoCore: em 9.1, 9.2 e 9.3 ele só prova que o driver carrega, que a ausência do hardware não atrapalha a partida e que o restante do sistema continua funcionando.

### 9.1 Wi-Fi

`iokit/BCM43430Wifi` identifica o chip pelo registrador de ID e tem os dois caminhos. No 3B ele entrou em uma rede WPA2 na placa, com o XNU anterior (commit `bca2b94`). No 3B+ nunca foi executado.

| Falta | 3B+ | 3B | Pi 2 v1.2 | Solução | Referência |
|---|---|---|---|---|---|
| Compilar e carregar o driver | sim | sim | o nó do rádio não casa e nada é iniciado | Kext com `BCM2837SDIODevice` como provider, no Kernel Collection | `add_kext_bundle` e `kc-arm64-bcm2837.nix` do PureDarwin |
| Firmware, NVRAM e CLM | `brcmfmac43455-sdio` | `brcmfmac43430-sdio` | não usa | Arquivos fixados por commit e SHA-256, lidos pelo kernel depois de montar a raiz | Linux `brcmfmac/firmware.c`; RPi-Distro `firmware-nonfree` |
| Aparecer nos menus e reconectar sozinho | sim | sim | não usa | O driver passa a ser um `IO80211Controller` e responde aos pedidos Apple80211 (busca, conexão, estado, sinal) | `IO80211Family` e `wifiutil/pdwifi.c` do PureDarwin |
| Alimentação e relógio do rádio | `WL_ON` no expansor, 32 kHz no GPIO43 | igual | não usa | Ligar pelo mailbox antes da identificação | DTS do Raspberry Pi: `wifi_pwrseq`, `bt_pins` |

### 9.2 Bluetooth

`iokit/BCM43430Bluetooth` usa a UART PL011. No 3B o controlador recebeu o patch e fez busca na placa. No 3B+ nunca foi executado.

| Falta | 3B+ | 3B | Pi 2 v1.2 | Solução | Referência |
|---|---|---|---|---|---|
| Compilar e carregar o driver | sim | sim | sem o nó `bluetooth` no DTB, não inicia | Kext sobre o nó da PL011 | Linux `hci_bcm.c` |
| Patch do controlador | `BCM4345C0.hcd`, com RTS/CTS | `BCM43430A1.hcd`, sem controle de fluxo | não usa | Escolha pela versão lida da ROM (`0x6119` ou `0x2209`) | Linux `btbcm.c`; RPi-Distro `bluez-firmware` |
| Pareamento pelos menus | sim | sim | não usa | Oferecer a mesma interface HCI que o `pdbluetoothd` já usa nos adaptadores USB. Essa pilha é só Bluetooth LE: aparelhos apenas clássicos não vão parear | `PDBluetoothHCI.h` do PureDarwin |

### 9.3 Som pelo HDMI

Igual nos três modelos. O firmware controla o HDMI, então o som passa por ele.

| Falta | Solução | Referência |
|---|---|---|
| Canal com o firmware (VCHIQ) fora do build | Kext a partir de `iokit/BCM2837VCHIQ`, ligado ao nó `mailbox@7e00b840` | Linux `vchiq_arm.c` |
| Nenhum cliente de áudio | Saída sobre o IOAudioFamily que usa o serviço `AUDS`, com destino HDMI, ao lado da saída P2 | Linux `bcm2835-audio/bcm2835-vchiq.c` |

### 9.4 Tela preta antes do login

Igual nos três modelos.

| Falta | Solução | Referência |
|---|---|---|
| Cada programa liga centenas de bibliotecas do zero | Gerar o cache compartilhado do `dyld` para ARM64 e colocá-lo na imagem | `tools/dyld-cache-builder` e `nix/image/shared-cache.sh` do PureDarwin, hoje só x86_64 |
| Papel de parede de 2560x1600 desfocado antes da primeira janela | Medir e reduzir esse trabalho sem trocar o AppKit | `LoginStyle.m` do PureDarwin |

### 9.5 USB ligado depois da partida

| Falta | Solução | Referência |
|---|---|---|
| Portas dos hubs são lidas uma única vez | Acompanhar mudanças de porta e publicar ou retirar o dispositivo. Vale para os hubs internos do LAN9514 (Pi 2B e 3B) e do LAN7515 (3B+) | USB 2.0, seção 11.24; FreeBSD `usb_hub.c` |

### 9.6 Aceleração gráfica: fora por falta de quem a use

`iokit/BCM2837V3D` existe, mas o desktop do PureDarwin para ARM64 não tem uma interface gráfica capaz de usá-lo nesta placa. As opções conhecidas passam por Mesa e DRM, que `docs/gpu-opengl-plan.md` proíbe como substitutos. O desktop continua desenhado pela CPU.

## Fontes que não puderam ser abertas

- **BCM2835 ARM Peripherals** (`datasheets.raspberrypi.com`): bloqueado pela rede deste ambiente. A cópia encontrada na web estava cortada antes do capítulo de USB. Os registradores vieram dos drivers do Linux, do FreeBSD e do U-Boot.
- **Datasheet do LAN7800** (`ww1.microchip.com`): bloqueado. O significado de `BIR` vem dos drivers `lan78xx.c` e `if_muge.c`.

O databook do DWC2 é da Synopsys e não é público.

## Próximos passos

1. Concluir 9.1 a 9.5 e testar tudo junto no emulador.
2. Confirmar no Pi 3B+, depois no Pi 3B e no Pi 2B v1.2.
