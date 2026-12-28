<!-- cabecalho -->
<p align="center">
  <a href="README.md"><img src="assets/docs/banner.png" width="100%" alt="Hexley e as sete listras do PureDarwin 2026 para Raspberry Pi 2, 3 e 3B+"></a>
</p>
<p align="center"><b>Início</b> · <a href="docs/catalog.md">Catálogo</a> · <a href="docs/implementation-audit.md">Auditoria</a> · <a href="docs/device-support.md">Placas</a> · <a href="docs/qemu-boot-evidence.md">Testes</a> · <a href="architecture.md">Arquitetura</a> · <a href="docs/backlog.md">Pendências</a></p>
<table>
  <tr>
    <td width="33%" align="center"><a href="assets/docs/boot.png"><img src="assets/docs/boot.png" alt="Partida"></a><br><sub><b>Partida</b></sub></td>
    <td width="33%" align="center"><a href="assets/docs/login.png"><img src="assets/docs/login.png" alt="Login"></a><br><sub><b>Login</b></sub></td>
    <td width="33%" align="center"><a href="assets/docs/desktop.png"><img src="assets/docs/desktop.png" alt="Área de trabalho"></a><br><sub><b>Área de trabalho</b></sub></td>
  </tr>
</table>
<p align="center"><sub>Telas da imagem atual no emulador, com o DTB do Pi 3B+.</sub></p>
<!-- /cabecalho -->

# PureDarwin 2026 para Raspberry Pi 2, 3 e 3B+

Este repositório tem um único produto: **PureDarwin 2026.12.1 / Darwin 25.5.0 / XNU 12377.121.6 para a família Raspberry Pi BCM2837**, limitado a estes modelos:

- Raspberry Pi 2 Model B **v1.2** (BCM2837A1, ARM64).
- Raspberry Pi 2 Model B **v1.3** (BCM2837B0, ARM64).
- Raspberry Pi 3 Model B (BCM2837, ARM64).
- Raspberry Pi 3 Model B+ (BCM2837B0, ARM64).

O Raspberry Pi 2 Model B v1.0/v1.1 usa BCM2836/ARMv7 de 32 bits e não pertence a este alvo ARM64. Nenhum outro modelo de Raspberry Pi ou plataforma genérica faz parte do produto.

## Build atual

A origem do sistema é o upstream oficial `PureDarwin/PureDarwin`, fixado por commit no script. O repositório `dbtechnologia/xnu-iokit-pi3` contém apenas a integração e o produto Raspberry Pi. O ponto de entrada de imagem atualmente existente é:

```sh
tools/build_puredarwin2026_rpi3_boot.sh
```

Ele produz um artefato experimental usando `rpi_arm64_defconfig` e o control-DTB `bcm2837-rpi-3-b` compartilhado. O U-Boot entrega ao EFI loader o FDT real fornecido pelo firmware; esse FDT, e não o control-DTB, identifica a placa. Isso não substitui a validação física de cada modelo. A validação física em Pi 2 v1.2/v1.3, Pi 3B e Pi 3B+ continua obrigatória; não deve ser presumida.

A imagem traz o desktop Argon do PureDarwin com AppKit, desenhado pela CPU, teclado, mouse e armazenamento USB, Ethernet dos três modelos, som pelo P2 e pelo HDMI, e Wi-Fi e Bluetooth LE do 3B e do 3B+. Aceleração gráfica não está na imagem. O que cada item já provou, e onde, está na [auditoria](docs/implementation-audit.md).

## Regra de integração

Um kernel BCM2837 comum pode atender aos três modelos, mas diferenças de placa precisam ser resolvidas pelo FDT e pelos drivers: rádio ausente no Pi 2 v1.2/v1.3, LAN9514 versus LAN7515/LAN7800, rádios diferentes no Pi 3B+, e roteamento PWM/GPIO de áudio. Não duplicar código por placa quando o SoC e o contrato do dispositivo forem iguais; usar dados de FDT para as diferenças reais.

**Nota de arquitetura:** Pi 2 Model B v1.1 usa BCM2836/Cortex-A7/ARMv7 e requer uma trilha 32-bit separada; a imagem bootstrap ARM64 atual não o suporta. Pi 2 v1.2/v1.3 e Pi 3/3B+ usam a trilha ARM64, com matching por FDT/revisão.

## Estado

Problemas encontrados, soluções, referências e o estado de cada item por modelo estão na [auditoria](docs/implementation-audit.md). A [evidência de boot em QEMU](docs/qemu-boot-evidence.md) registra o emulador e os testes no Pi 3B+ físico. As fases e os critérios de VM estão no [plano de execução](docs/implementation-execution-plan.md). Pi 2B e Pi 3B ainda não foram testados em placa.

Consulte [compatibilidade dos modelos](docs/device-support.md), [arquitetura](architecture.md) e [gates de migração](docs/puredarwin-2026-migration.md). CI estático, compilação, geração da imagem e boot físico são resultados distintos. Nenhum deles deve ser declarado concluído sem evidência específica.
