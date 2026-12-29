<!-- cabecalho -->
<p align="center">
  <a href="../README.md"><picture><source media="(max-width: 600px)" srcset="../assets/docs/banner-small.png"><img src="../assets/docs/banner.png" width="100%" alt="Hexley e as sete listras do PureDarwin 2026 para Raspberry Pi 2, 3 e 3B+"></picture></a>
</p>
<p align="center">
  <a href="../README.md"><kbd>Início</kbd></a>
  <a href="catalog.md"><kbd>Catálogo</kbd></a>
  <a href="implementation-audit.md"><kbd>Auditoria</kbd></a>
  <a href="device-support.md"><kbd>Placas</kbd></a>
  <a href="kernel-functions.md"><kbd>Kernel</kbd></a>
  <a href="qemu-boot-evidence.md"><kbd>Testes</kbd></a>
  <a href="../architecture.md"><kbd>Arquitetura</kbd></a>
  <a href="backlog.md"><kbd>Pendências</kbd></a>
</p>
<!-- /cabecalho -->

# Reuso BSD/FreeBSD no PureDarwin 2026 Raspberry Pi

## Decisão arquitetural obrigatória

Não reimplementar serviços que já existem no XNU/PureDarwin. XNU já combina Mach, BSD e IOKit. O BSD fornece VFS/filesystems, sockets, TCP/IP, routing, ifnet e APIs POSIX; IOKit continua sendo o contrato de publicação e gerenciamento dos dispositivos. Para drivers FreeBSD que PureDarwin suporta, usar **fbsdkpi** em vez de portar cada driver para C++/IOKit. Para controladores SoC sem wrapper fbsdkpi compatível, preservar um provider IOKit pequeno e portar/reutilizar o engine BSD abaixo da fronteira apropriada.

Referências primárias consultadas:
- [<kbd>PureDarwin Source Tree</kbd>](https://puredarwin.org/handbook/source-tree.html)
- [<kbd>PureDarwin fbsdkpi</kbd>](https://puredarwin.org/handbook/drivers/fbsdkpi.html)
- [<kbd>PureDarwin Networking</kbd>](https://puredarwin.org/handbook/drivers/network.html)
- [<kbd>PureDarwin Storage</kbd>](https://puredarwin.org/handbook/drivers/storage.html)
- [<kbd>PureDarwin USB e áudio</kbd>](https://puredarwin.org/handbook/drivers/usb.html)
- [<kbd>PureDarwin ARM64 BCM2837 target</kbd>](https://puredarwin.org/handbook/targets/arm64-bcm2837.html)
- [<kbd>FreeBSD ARM64 GENERIC</kbd>](https://cgit.freebsd.org/src/tree/sys/arm64/conf/GENERIC?id=7d888a5b2be1c303d978a9ecbe51ab7b42449feb)
- [<kbd>FreeBSD: dwcotg e smsc no RPi3</kbd>](https://cgit.freebsd.org/src/commit/?id=589951c76a3ff5d3b1105af03d66e676c83dbffc)

## Matriz de solução: reutilizar, adaptar ou manter IOKit nativo

| Função | Implementação existente reutilizável | Integração correta no Raspberry Pi |
|---|---|---|
| TCP/IP, sockets, routing, firewall, interfaces BSD | BSD dentro do XNU | Não escrever stack nova. Registrar NIC por IONetworkingFamily/IOEthernetController ou wrapper fbsdkpi; deixar BSD gerir ifnet/IP/DHCP/DNS/configd. |
| Ethernet LAN9514 (Pi 2 v1.2/v1.3 e Pi 3B) | FreeBSD `if_smsc`/driver `smsc`; FreeBSD Broadcom arm64 inclui `dwcotg` + `smsc` especificamente para RPi3 | Reutilizar protocolo/quirks e tabelas USB do driver FreeBSD através de fbsdkpi USB (`PDFreeBSDKPIUSB` e `pd_fbsd_usb.cpp`) se o transporte e APIs exigidos estiverem cobertos. Adaptar somente matching USB, power/PHY e callbacks que não caibam no shim. |
| Ethernet LAN7800 (Pi 3B+) | FreeBSD/Linux USB NIC code deve ser auditado por IDs e suporte LAN78xx; PureDarwin também tem caminho LinuxKPI | Prioridade: verificar se a revisão FreeBSD `smsc` cobre LAN78xx; se não, reutilizar Linux `lan78xx` via LinuxKPI ou manter o driver local já existente. Não associar LAN7800 a LAN9514 por semelhança de fabricante. |
| USB host DWC2 | FreeBSD `dwcotg` existe e está explicitamente selecionado em `std.broadcom` para RPi3; driver local BCM2837DWC2 já implementa a ponte IOKit | Reusar algoritmo/quirks de host DWCOTG como referência/port quando APIs e register model coincidirem. O host controller precisa de provider MMIO/IRQ/DMA IOKit e um único dono de root hub/enumeração. O shim fbsdkpi USB de interface não substitui por si só um host controller. |
| HID, USB mass storage, hubs e classes | IOUSBFamily, IOUSBHIDDriver, IOUSBCompositeDriver, AppleUSBMergeNub, IOUSBMassStorageClass do PureDarwin | Habilitar as famílias/classes existentes na KC e validar matching/enumeração; não reimplementar HID, SCSI ou mass storage. |
| SD/SDIO host | FreeBSD tem mmc/mmcsd/sdhci e drivers Broadcom; PureDarwin tem IOStorageFamily e já teve PDBcm2835SD no alvo BCM2837 | Reusar lógica SDHCI/MMC/SDIO compatível, mas manter o controller BCM2837/FDT/clock/reset/DMA como provider específico. Publicar IOMedia via IOStorageFamily; usar ext4 existente para root. SD boot e SDIO Wi-Fi são funções distintas. |
| Partições e ext4 | IOStorageFamily, IOGUIDPartitionScheme/IOFDiskPartitionScheme, ext4 + Ext4FileSystemDriver | Não implementar VFS/ext4 novo. Fechar somente o caminho controller → block device → partition → ext4 → root mount. |
| Wi-Fi | fbsdkpi fornece FreeBSD net80211, LinuxKPI e PDFBSDWlan; PureDarwin usa drivers FreeBSD/Linux através dessas camadas | Avaliar FreeBSD/Linux brcmfmac para CYW43438/CYW43455, com transporte SDIO, firmware/NVRAM/CLM e compatibilidade LinuxKPI. Se o transporte SDIO/LinuxKPI não cobrir o chip, completar o adaptador de bus; não criar stack 802.11/WPA nova. |
| Bluetooth | HCI e protocolos/userland BSD existentes (NetBSD/FreeBSD tools e stacks usados pelo PureDarwin) | Usar PL011/H4 + firmware do chip; integrar HCI/L2CAP/SDP/RFCOMM/HID/BLE com stack e daemons existentes. Só o UART/BT_ON/RTS-CTS e firmware são específicos da placa. |
| GPIO/I2C/SPI/PWM/DMA/IRQ | FreeBSD tem gpiobus, iicbus, spibus, pwm, DMA e drivers bcm2835; XNU tem IOKit/IOInterruptController | Reusar semântica e rotinas de periférico, mas criar/adaptar provider IOKit BCM2837 para MMIO, FDT, interrupções, cache/DMA e power. Não transportar estruturas busdev/iicbus diretamente para XNU. |
| Velocidade do processador, temperatura e alimentação | FreeBSD `bcm2835_cpufreq.c`: pedidos ao firmware e números dos relógios | Adaptado em `iokit/BCM2837Clock`: um serviço IOKit do kernel Darwin sobre a mailbox que já existia. Veja [<kbd>funções do kernel</kbd>](kernel-functions.md). |
| Números aleatórios | FreeBSD `bcm2835_rng.c`: registradores e tempo de aquecimento | Adaptado no U-Boot (`patches/u-boot-bcm2835-rng.patch`); o loader entrega a semente ao kernel Darwin pelo protocolo EFI de números aleatórios, sem driver novo no XNU. |
| VCHIQ/VideoCore | Implementação Linux/Raspberry Pi VCHIQ e DRM vc4; FreeBSD/DRM tem infraestrutura de compatibilidade parcial | Reusar protocolo VCHIQ e validação VC4 existentes. Manter glue IOKit de mailbox/DMA/IRQ/user-client; portar DRM vc4 por LinuxKPI/fbsdkpi apenas se as APIs ARM platform-device e dependências estiverem satisfeitas. |
| Framebuffer e desktop | IOGraphicsFamily, IOGOPFramebuffer, PDIOSurface, CoreGraphics/QuartzCore, neuswc/neuwld | Usar GOP como console/scanout inicial; integrar backend framebuffer/input e WindowServer. V3D acelerado é etapa separada; não bloquear AppKit básico em framebuffer por falta de V3D. |
| AppKit e userland | Darwin 25/PureDarwin frameworks, objc4, Foundation, CoreGraphics, CoreText, QuartzCore, launchd | Consumir frameworks existentes. Corrigir closure, ABI, fontes, input/display e memória; não reimplementar AppKit. |

## Regras para decidir se um driver vai por fbsdkpi

1. Classificar o driver como PCI, USB interface, FDT/MMIO, SDIO, UART ou framework/userland.
2. Usar o wrapper existente apropriado: Ethernet/WLAN via `PDFBSDEthernet.cpp`/`PDFBSDWlan.cpp`; USB interface via `pd_fbsd_usb.cpp`; DRM platform device via `PDDRMPlatformDevice.cpp`.
3. Não presumir que um wrapper serve para qualquer bus. `PDFreeBSDKPIUSB` adapta uma interface USB; não fornece automaticamente DWC2 host controller, SDHCI, SDIO ou MMIO platform bus.
4. Se o FreeBSD driver usa iflib, construir com o modo IFLIB; se usa LinuxKPI, construir com LINUXKPI; se é ifnet puro, usar o modo correspondente de fbsdkpi.
5. Preservar fontes, avisos e licenças upstream; fixar commit; manter alterações de compatibilidade em glue/patches pequenos.
6. Declarar Info.plist matching, dependências de kext, arquitetura arm64, boot/aux KC e firmware em Nix.
7. Testar attach/detach, IRQ, DMA/cache, transferências, stop/restart, recovery e hardware real. Compilar não é prova de funcionamento.

## Correções de classificação do backlog

- BSD TCP/IP, VFS, sockets e POSIX **não são subsistemas a implementar**: já fazem parte do XNU. A tarefa é conectar e testar os drivers.
- ext4, partições, IOStorageFamily, IOUSBFamily, HID e class drivers já existem em PureDarwin: a tarefa é selecioná-los na imagem/KC e validar o encadeamento.
- Wi-Fi não requer stack nova: usar IO80211Family + net80211/LinuxKPI/fbsdkpi e fornecer transporte SDIO/firmware do Cypress.
- Ethernet USB deve priorizar o driver FreeBSD/Linux existente por fbsdkpi antes de manter uma implementação local paralela.
- DWC2, SDHCI, GPIO, DMA, mailbox/VCHIQ e display continuam exigindo adaptação de plataforma BCM2837: a camada BSD não descobre sozinha MMIO/FDT nem substitui IOKit.
- Pi 2 v1.1 BCM2836/ARMv7 é um alvo distinto; nenhum driver ARM64/fbsdkpi arm64 habilita essa revisão por si só.

## Critério de conclusão

O trabalho deixa de ser “criar tudo” e passa a ser fechar uma matriz de integração: fonte upstream reutilizada, camada fbsdkpi/IOKit correta, bundle e firmware na KC/imagem, matching e operação observável. A implementação local só permanece onde existe diferença real de hardware, bus ou contrato Darwin.
