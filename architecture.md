<!-- cabecalho -->
<p align="center">
  <a href="README.md"><picture><source media="(max-width: 600px)" srcset="assets/docs/banner-small.png"><img src="assets/docs/banner.png" width="100%" alt="Hexley e as sete listras do PureDarwin 2026 para Raspberry Pi 2, 3 e 3B+"></picture></a>
</p>
<p align="center">
  <a href="README.md"><kbd>Início</kbd></a>
  <a href="docs/catalog.md"><kbd>Catálogo</kbd></a>
  <a href="docs/implementation-audit.md"><kbd>Auditoria</kbd></a>
  <a href="docs/device-support.md"><kbd>Placas</kbd></a>
  <a href="docs/kernel-functions.md"><kbd>Kernel</kbd></a>
  <a href="docs/qemu-boot-evidence.md"><kbd>Testes</kbd></a>
  <kbd><b>Arquitetura</b></kbd>
  <a href="docs/backlog.md"><kbd>Pendências</kbd></a>
</p>
<!-- /cabecalho -->

# PureDarwin 2026 — Raspberry Pi BCM2837

## Alvo de hardware

Um único sistema ARM64 para três placas:

| Placa | SoC | CPU | Diferenças de placa relevantes |
|---|---|---|---|
| Raspberry Pi 2 Model B v1.2 | BCM2837 | Cortex-A53 | Sem Wi-Fi/Bluetooth integrados; LAN9514; PWM1 de áudio no GPIO45 |
| Raspberry Pi 3 Model B | BCM2837 | Cortex-A53 | LAN9514; CYW43438/BCM43430 para Wi-Fi/Bluetooth; PWM de áudio no GPIO41 |
| Raspberry Pi 3 Model B+ | BCM2837B0 | Cortex-A53 | LAN7515/LAN7800; CYW43455/BCM4345C0; diferenças de clock e GPIO |

Pi 2 Model B v1.0/v1.1 é BCM2836/ARMv7 de 32 bits e não integra este alvo ARM64.

## Caminho de build existente

- Entrada: `tools/build_puredarwin2026_rpi3_boot.sh`.
- Kernel: XNU 12377.121.6, configuração BCM2837 ARM64.
- Imagem Nix de origem: `image-arm64-bcm2837`.
- Origem do sistema: upstream oficial `PureDarwin/PureDarwin`, fixado por commit no script.
- Firmware: firmware oficial Raspberry Pi, fixado por commit.
- Bootloader: U-Boot upstream v2026.10 ARM64; usa o perfil de controle BCM2837 Pi 3B compartilhado, mas o boot exige e passa o FDT real do firmware de cada placa ao EFI loader.
- EFI: xnu-loader ARM64, com FDT de firmware preservado.
- Saída: `build/puredarwin-2026-rpi3-boot/`.

O artefato atual é experimental e usa `rpi_arm64_defconfig` com o control-DTB `bcm2837-rpi-3-b` compartilhado. O firmware deve fornecer o FDT real da Pi 2 v1.2, Pi 3B ou Pi 3B+; a identificação e os drivers devem seguir esse FDT. Cada modelo ainda exige validação física independente. O build atual ainda não incorpora todos os drivers locais `iokit/` ao Kernel Collection XNU 12377; não é o sistema completo.

## Contratos entre camadas

1. **Firmware/boot:** firmware de cada placa, U-Boot, EFI loader, FDT, mapa de memória e Kernel Collection precisam concordar.
2. **XNU:** configuração BCM2837, Cortex-A53, spin table, SMP, timer, QA7 local interrupt, ARMCTRL, DMA e MMIO.
3. **IOKit:** platform expert, personalities e drivers devem corresponder aos nós FDT reais. Cada vetor de interrupção precisa de registro, sincronização, desregistro e rollback simétricos.
4. **Armazenamento:** SDHCI/SD host, bloco, partições, filesystem e montagem da raiz precisam formar um caminho único verificável.
5. **Periféricos:** USB DWC2, hubs, Ethernet, Wi-Fi/Bluetooth opcionais, PWM áudio, VCHIQ e V3D; selecionar pelo hardware detectado, não por suposições de que todas as placas têm os mesmos componentes.
6. **Userland:** ABI Darwin 25, Mach/syscalls, dyld, libSystem, launchd e serviços precisam corresponder ao kernel e à raiz.

## Reuso BSD/FreeBSD e fbsdkpi

O BSD de XNU já fornece a personalidade UNIX, VFS, sockets, TCP/IP, routing e interfaces POSIX. PureDarwin ainda fornece IOStorageFamily, ext4/Ext4FileSystemDriver, IOUSBFamily, HID, IONetworkingFamily, IO80211Family e fbsdkpi. Esses subsistemas não devem ser tratados como implementações ausentes.

A estratégia de drivers deve seguir `docs/bsd-reuse-matrix.md`:
- FreeBSD/Linux drivers que tenham wrapper compatível entram via fbsdkpi (Ethernet/WLAN, USB interface, DRM platform device), sem duplicar o protocolo.
- DWC2 host controller e SDHCI/SDIO BCM2837 precisam de provider IOKit para FDT/MMIO/IRQ/DMA; fbsdkpi USB de interface não substitui um host controller.
- LAN9514 deve avaliar primeiro FreeBSD `smsc`; LAN7800 deve avaliar FreeBSD `smsc`/LinuxKPI `lan78xx` por IDs e cobertura antes de manter driver próprio.
- Wi-Fi Cypress é um `IO80211Controller` (IO80211Family) sobre o transporte SDIO; o firmware do rádio faz WPA. Não criar stack WPA/802.11 paralela.
- Bluetooth da placa é um `PDUSBBluetooth` sobre a PL011: a pilha é o `pdbluetoothd` do PureDarwin.
- Som pelo HDMI passa pelo VCHIQ e pelo serviço `AUDS`, como saída do IOAudioFamily.
- Reutilizar IOStorageFamily/ext4, IOUSB class drivers, HCI e userland existentes; o trabalho local é matching, dependências, bundle/KC, firmware e glue BCM2837.

## Regras de engenharia

- Reutilizar os contratos genéricos já existentes em XNU/IOKit; adicionar somente o suporte BCM2837 necessário.
- Uma implementação compartilhada para o SoC, com diferenças de placa fornecidas pelo FDT.
- Manter o código de plataforma limitado à família BCM2837/BCM2837B0.
- Fixar fontes externas por commit imutável e verificar origem.
- Conferir API/ABI, inclusão no build, símbolos, matching, ordem de inicialização, interrupções, DMA e interface consumidora.
- Não confundir sucesso de CI com boot físico. Validar separadamente Pi 2 v1.2, Pi 3B e Pi 3B+.
