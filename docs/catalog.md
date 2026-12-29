<!-- cabecalho -->
<p align="center">
  <a href="../README.md"><img src="../assets/docs/banner.png" width="100%" alt="Hexley e as sete listras do PureDarwin 2026 para Raspberry Pi 2, 3 e 3B+"></a>
</p>
<p align="center"><a href="../README.md">Início</a> · <b>Catálogo</b> · <a href="implementation-audit.md">Auditoria</a> · <a href="device-support.md">Placas</a> · <a href="qemu-boot-evidence.md">Testes</a> · <a href="../architecture.md">Arquitetura</a> · <a href="backlog.md">Pendências</a></p>
<!-- /cabecalho -->

# Catálogo do sistema

Ponto de entrada das anotações. Cada parte tem uma etiqueta, usada também na [auditoria](implementation-audit.md), no [issue #5](https://github.com/dbtechnologia/xnu-iokit-pi3/issues/5) e nos commits. Antes de criar um driver, serviço ou patch, procure a etiqueta aqui: cada função tem um só dono.

- **Problema e solução com fonte:** [auditoria](implementation-audit.md).
- **Defeitos já resolvidos, numerados:** [evidência de boot em QEMU](qemu-boot-evidence.md).
- **O que falta, por modelo:** issue #5.
- **O que muda em cada build:** histórico no fim desta página.

## Partes e donos

| Etiqueta | Função | Código | De quem depende | Quem usa | Modelos |
|---|---|---|---|---|---|
| `BOOT` | Firmware, U-Boot, listras, Hexley | `patches/u-boot-boot-screen.patch`, `assets/boot`, script de build | `start.elf`, DTB | `LOADER` | todos |
| `LOADER` | Entrega o DTB da placa e a memória ao XNU | `patches/puredarwin-bcm2837-xnu-loader.patch` | `BOOT` | `KERNEL` | todos |
| `KERNEL` | XNU 12377, cabeçalho de partida, interrupções locais | `patches/puredarwin-bcm2837-xnu-board.patch`, `-xnu-cpuic.patch`, `iokit/BCM2837InterruptController`, `BCM2837LocalIntc` | `LOADER` | todos os drivers | todos |
| `ARMIO` | Nós do DTB, arquivos de firmware, mailbox, DMA | `iokit/BCM2837ArmIO`, `BCM2837Mailbox`, `BCM2837DMA` | `KERNEL` | todos os drivers | todos |
| `SD` | Cartão e raiz | `iokit/BCM2837SDHost` | `ARMIO`, IOStorageFamily | ext4, msdosfs | todos |
| `SDIO` | Barramento do rádio | `iokit/BCM2837SDHCI` | `ARMIO` | `WIFI` | 3B, 3B+ |
| `USB` | Controlador, hubs, conexão com o sistema em uso | `iokit/BCM2837DWC2`, `patches/puredarwin-bcm2837-xnu-usb.patch` | `ARMIO`, IOUSBFamily | teclado, mouse, pendrive, `REDE` | todos |
| `REDE` | Rede por cabo | `iokit/LAN7800Ethernet` (3B+), `iokit/SMSC9514Ethernet` (2B, 3B) | `USB`, IONetworkingFamily | configd | todos |
| `WIFI` | Wi-Fi nos menus | `iokit/BCM43430Wifi`, `patches/puredarwin-bcm2837-xnu-radio.patch` | `SDIO`, IO80211Family | `wifiutil`, menus | 3B, 3B+ |
| `BT` | Bluetooth LE | `iokit/BCM43430Bluetooth`, mesmo patch | `ARMIO` (PL011), PDUSBBluetooth | `pdbluetoothd` | 3B, 3B+ |
| `SOM-P2` | Saída analógica | `iokit/BCM2837PWM`, `BCM2837PWMAudio`, `patches/puredarwin-bcm2837-xnu-audio.patch` | `ARMIO`, IOAudioFamily | `coreaudiod` | todos |
| `SOM-HDMI` | Som pelo monitor | `iokit/BCM2837VCHIQ`, `BCM2837HDMIAudio` | `ARMIO`, IOAudioFamily | `coreaudiod` | todos |
| `DESKTOP` | Compositor, AppKit, Dock, login | PureDarwin, escolhido em `patches/puredarwin-bcm2837-nix-image.patch` | IOGOPFramebuffer | usuário | todos |
| `CACHE` | Cache compartilhado das bibliotecas | `nix/image/shared-cache.sh`, no patch da imagem | dyld | `DESKTOP`, todos os programas | todos |
| `LOG` | Relatório automático na partição FAT | `nix/image/pi-report.sh`, no patch da imagem | `SD`, msdosfs, `pd-dmesg-save` | quem testa | todos |
| `CANIVETE` | Tradutor de aplicativos x86_64. Avaliado, fora da imagem | PDPolyglot do PureDarwin; [avaliação](canivete.md) | `KERNEL` | aplicativos só x86_64 | todos |
| `DOC` | Cabeçalho comum destas páginas, com Hexley e as telas da imagem | `tools/docs_header.py`, `assets/docs` | `TESTE` (capturas) | quem lê | |
| `TESTE` | Partida no emulador e regras do build | `tools/qemu_boot_test.py`, `tools/build_puredarwin2026_rpi3_boot.sh`, CI | | | todos |

`iokit/BCM2837V3D`, `compat/netbt`, `tools/userland_staging` e `tools/bt_*_qemu_test.sh` são do XNU 7195 e não entram na imagem. Ficam como registro; não são um segundo caminho.

## O que inicia primeiro

| Etapa | Teclado e mouse | Rede por cabo | Wi-Fi, Bluetooth e som |
|---|---|---|---|
| U-Boot (EFI) | Teclado USB ativo (`usb start`, `stdin=usbkbd`). Mouse não tem uso nessa etapa | Driver presente, sem uso na partida | Não existe driver no U-Boot, e os rádios precisam de firmware lido do cartão |
| Kernel | Assim que o USB é enumerado, antes do launchd | Idem | Drivers sobem com o kernel. O Wi-Fi e o Bluetooth recebem o firmware assim que a raiz é montada, sem esperar o login |
| launchd | | DHCP por `net-hotplug` | Serviço de som, `pdbluetoothd` e reconexão do Wi-Fi |

## Como ler o relatório automático

O sistema grava sozinho na partição FAT do cartão, que abre em qualquer computador. A pasta é `RELATORIO/BOOT0001`, `BOOT0002` e assim por diante, com as cinco últimas partidas.

| Arquivo | Conteúdo |
|---|---|
| `RESUMO.TXT` | Uma linha por parte da placa: OK, PRONTO, FALHOU com o motivo, AUSENTE ou NÃO SE APLICA |
| `KERNEL.TXT` | Log completo do kernel |
| `ANTERIOR.TXT` | Log do kernel da partida anterior, inclusive de uma que travou depois do launchd |
| `SISTEMA.TXT` | Memória, discos, rede, rádio, programas que caíram e logs do desktop e do som |
| `IOREG.TXT`, `PROCESSO.TXT` | Árvore de drivers e programas em execução |

O log do kernel é gravado logo no início da partida. O resumo completo sai assim que a janela de login é desenhada, para não atrasá-la, e de novo depois de 1, 3, 7 e 15 minutos. O arquivo contém o nome da rede Wi-Fi e endereços MAC: confira antes de publicar. `pireport=0` nos boot-args desliga. Uma parada antes do launchd não deixa relatório; nesse caso, vale a foto da tela.

## Histórico de builds

Cada linha compara com a versão anterior. A imagem mais nova fica em cima.

| Versão | O que entrou | O que saiu ou mudou | Emulador | Placa (Pi 3B+) |
|---|---|---|---|---|
| Atual, depois de `9abb204` | Wi-Fi, Bluetooth LE e som HDMI; USB plug and play; cache de bibliotecas no ARM64; relatório automático; tabela de esperas com limites folgados | User clients próprios de Wi-Fi e Bluetooth; papéis de parede de 2560x1600; pausa das listras de 1,5 s para 0,5 s; contagem do U-Boot de 1 s para zero | três modelos passam em partida, pendrive recolocado e relatório; rede e desktop com cache | não testada |
| `9abb204` | Tela de partida com listras, Hexley e cabeçalho; som P2; cartão a 50 MHz; drivers com `-O2`; leitura de rede estacionada | Pontes USB duplicadas e o segundo servidor de som | três modelos passam | não testada |
| `8ddecfa` | Desktop Argon; rede LAN7800 | | 3B+ e 3B passam | 1ª partida: tela preta com ponteiro. 2ª: tela de login sem teclado e mouse |
| `76537b3` | Espera por USB que conecta tarde | | passa | console com prompt, teclado e mouse; rede ausente |
| `88ed118` a `70d79f4` | Primeira partida completa, console HDMI, reinício e desligamento | | passa | |
