<!-- cabecalho -->
<p align="center">
  <a href="../README.md"><picture><source media="(max-width: 600px)" srcset="../assets/docs/banner-small.png"><img src="../assets/docs/banner.png" width="100%" alt="Hexley e as sete listras do PureDarwin 2026 para Raspberry Pi 2, 3 e 3B+"></picture></a>
</p>
<p align="center">
  <a href="../README.md"><kbd>Início</kbd></a>
  <a href="catalog.md"><kbd>Catálogo</kbd></a>
  <a href="implementation-audit.md"><kbd>Auditoria</kbd></a>
  <a href="device-support.md"><kbd>Placas</kbd></a>
  <kbd><b>Kernel</b></kbd>
  <a href="qemu-boot-evidence.md"><kbd>Testes</kbd></a>
  <a href="../architecture.md"><kbd>Arquitetura</kbd></a>
  <a href="backlog.md"><kbd>Pendências</kbd></a>
</p>
<!-- /cabecalho -->

# Funções do kernel, por modelo

O kernel é o do Darwin 2026 (XNU 12377). Onde o chip precisa de um driver que o Darwin não tem, as regras do chip vêm do FreeBSD e são adaptadas ao IOKit. Uma função nova nunca cria um segundo caminho para algo que o PureDarwin já faz.

Estado: **emulador** quer dizer testado em `tools/qemu_boot_test.py`; **placa** quer dizer confirmado em teste físico; **escrito** quer dizer compilado e sem prova.

| Função | Etiqueta | Origem | 2B v1.2 | 3B | 3B+ |
|---|---|---|---|---|---|
| Quatro núcleos, interrupções, temporizador | `KERNEL` | XNU, com o controlador local do BCM2837 | emulador | emulador | placa |
| Velocidade da CPU, temperatura, tensão | `RELOGIO` | `bcm2835_cpufreq.c` (FreeBSD) | escrito | escrito | escrito |
| Cartão SD | `SD` | Registradores conforme `bcm2835.c` (Linux); IOStorageFamily | emulador | emulador | placa |
| USB: teclado, mouse, hub, pendrive | `USB` | `dwc_otg.c` (FreeBSD) | emulador | emulador | placa |
| USB: som e câmera | `SOM-USB` | `dwc_otg.c` (FreeBSD); `PDUSBAudio` e `PDUSBVideo` (PureDarwin) | escrito | escrito | escrito |
| Rede por cabo | `REDE` | `smsc95xx` e `lan78xx` (Linux), `if_smsc.c` e `if_muge.c` (FreeBSD); IONetworkingFamily | emulador | emulador | emulador |
| Adaptador de rede USB | `REDE` | `PDUSBNCM` (PureDarwin) | escrito | escrito | escrito |
| Wi-Fi | `WIFI` | Ver [<kbd>placas</kbd>](device-support.md) | não existe na placa | escrito | escrito |
| Bluetooth | `BT` | Ver [<kbd>placas</kbd>](device-support.md) | não existe na placa | escrito | escrito |
| Som pela saída P2 e pelo HDMI | `SOM-P2`, `SOM-HDMI` | Ver [<kbd>catálogo</kbd>](catalog.md) | escrito | escrito | escrito |
| Imagens de disco, HFS+, APFS, CD | `DISCOS` | PureDarwin | escrito | escrito | escrito |
| Números aleatórios do chip | `ACASO` | `bcm2835_rng.c` (FreeBSD), no U-Boot | escrito | escrito | escrito |
| Apagar a tela | `TELA` | Pedido ao firmware, `0x00040002` | escrito | escrito | escrito |
| Reiniciar e desligar | `KERNEL` | Watchdog do BCM2837 | emulador | emulador | emulador |

## Leituras para programas

| Nome (`sysctl`) | Conteúdo |
|---|---|
| `kern.pd_soc.temperature` | Temperatura do chip, em milésimos de grau |
| `kern.pd_soc.arm_clock`, `kern.pd_soc.arm_clock_max` | Velocidade atual e máxima da CPU, em Hz |
| `kern.pd_soc.throttled` | Avisos de tensão baixa e de calor, como em `vcgencmd get_throttled` |
| `kern.pd_soc.display_blank` | 1 apaga a tela, 0 acende |

## Fora desta imagem

| Função | Motivo |
|---|---|
| 3D por V3D/OpenGL | Vem na imagem seguinte, por decisão de 29-12-2026 |
| I2C, SPI e GPIO do conector de 40 pinos | Nenhum programa da imagem usa. O kernel já tem as famílias `PDI2CFamily` e `PDSPIFamily`; falta o driver do chip |
| Suspender | O BCM2837 não tem estado de suspensão. O menu do sistema oferece apagar a tela |
