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

# Áudio — Raspberry Pi BCM2837

O áudio analógico usa os dois canais do bloco PWM BCM2835/2837, alimentados por DMA.

## Roteamento por placa

| Placa | PWM0 | PWM1 |
|---|---:|---:|
| Pi 2 Model B v1.2 | GPIO40 | GPIO45 |
| Pi 3 Model B | GPIO40 | GPIO41 |
| Pi 3 Model B+ | GPIO40 | GPIO41 |

O driver deve ler o compatible da raiz FDT e configurar somente o par de pinos correspondente. O Pi 2 v1.2 usa `raspberrypi,2-model-b-rev2`; as Pi 3 usam `raspberrypi,3-model-b` e `raspberrypi,3-model-b-plus`. Não inferir o roteamento apenas pelo SoC, pois os três compartilham BCM2837/BCM2837B0.

Fontes de referência: [<kbd>Pi 2 v1.2 DTS</kbd>](https://github.com/raspberrypi/linux/blob/rpi-6.18.y/arch/arm/boot/dts/broadcom/bcm2837-rpi-2-b.dts), [<kbd>Pi 3B DTS</kbd>](https://github.com/raspberrypi/linux/blob/rpi-6.18.y/arch/arm/boot/dts/broadcom/bcm2710-rpi-3-b.dts) e [<kbd>Pi 3B+ DTS</kbd>](https://github.com/raspberrypi/linux/blob/rpi-6.18.y/arch/arm/boot/dts/broadcom/bcm2710-rpi-3-b-plus.dts).

## Integração

- `BCM2837PWM`: mapeia os registradores, configura o clock e muxa os GPIOs.
- `BCM2837DMA`: transfere amostras para o FIFO PWM.
- `BCM2837PWMAudioDevice`: expõe o dispositivo pela API IOAudioFamily.
- `BCM2837GPIO`: serializa atualizações de GPFSEL para evitar perda de bits entre drivers.

O kext `BCM2837Audio` reúne os três drivers (`patches/puredarwin-bcm2837-xnu-audio.patch`). O DTB do firmware traz `pwm@7e20c000` desligado, e o loader descarta nós desligados; o script de imagem grava `status = "okay"` na cópia que vai para o cartão. No QEMU, que não tem PWM, a propriedade `sim-only` no nó mantém os registradores em RAM.

## Saída HDMI

O firmware controla o HDMI, por isso o som não passa por registradores. `BCM2837VCHIQ` abre o canal com o VideoCore em uma thread própria e só se registra depois de conectado. `BCM2837HDMIAudio` usa o serviço `AUDS` como outra saída do IOAudioFamily, em 48 kHz estéreo de 16 bits, com o volume aplicado pelo firmware. No QEMU não há VideoCore: o serviço nunca aparece.

## Validação necessária

Em cada placa, confirmar GPIO/PWM, clock efetivo, frequência de amostragem, DMA, canais esquerdo/direito, mute e parada limpa. A compilação do driver não prova saída física de áudio. A Pi 2 v1.2 deve ser testada separadamente para garantir que PWM1 esteja no GPIO45.
