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

O build atual prepara o boot-chain e a imagem-base do PureDarwin. O patch integra o platform expert upstream aos modelos suportados e inclui no bundle IOKit o bus `arm-io`, os controladores de interrupção e o driver SDHCI; a presença efetiva no Kernel Collection e a montagem da raiz ainda dependem do build e da validação. Os demais drivers locais de `iokit/` ainda não estão todos integrados. Portanto, o artefato ainda não é o sistema completo solicitado: faltam Wi-Fi, Bluetooth, áudio e V3D. O desktop Argon do PureDarwin, com AppKit, está na imagem e é desenhado pela CPU; ele e a Ethernet do Pi 3B+ passam no emulador e aguardam teste na placa (veja [evidência](docs/qemu-boot-evidence.md)).

## Regra de integração

Um kernel BCM2837 comum pode atender aos três modelos, mas diferenças de placa precisam ser resolvidas pelo FDT e pelos drivers: rádio ausente no Pi 2 v1.2/v1.3, LAN9514 versus LAN7515/LAN7800, rádios diferentes no Pi 3B+, e roteamento PWM/GPIO de áudio. Não duplicar código por placa quando o SoC e o contrato do dispositivo forem iguais; usar dados de FDT para as diferenças reais.

**Nota de arquitetura:** Pi 2 Model B v1.1 usa BCM2836/Cortex-A7/ARMv7 e requer uma trilha 32-bit separada; a imagem bootstrap ARM64 atual não o suporta. Pi 2 v1.2/v1.3 e Pi 3/3B+ usam a trilha ARM64, com matching por FDT/revisão.

## Auditoria e rota

A matriz completa do que já está integrado, do que existe apenas como fonte, das dependências em aberto e dos testes necessários está em [auditoria integral](docs/implementation-audit.md). A ordem de implementação, estratégia de VM/QEMU, loop de regressão e critérios de release estão em [plano mestre de execução](docs/implementation-execution-plan.md). O caminho de USB e Ethernet está detalhado em [plano USB](docs/usb-support-plan.md), e as fases estão em [rota de implementação](docs/implementation-route.md).

## Estado

A imagem inicializa até o shell root em QEMU `raspi3b`: quatro CPUs, raiz ext4 no cartão, launchd, configd, teclado USB, console HDMI e serial. O **Pi 3B+ físico chegou ao prompt de root em 28-12-2026**; Pi 2B e Pi 3B ainda não foram testados, e a Ethernet não funciona ainda. Evidência, limites e roteiro do próximo teste físico: [boot em QEMU](docs/qemu-boot-evidence.md).

Consulte [compatibilidade dos modelos](docs/device-support.md), [arquitetura](architecture.md) e [gates de migração](docs/puredarwin-2026-migration.md). CI estático, compilação, geração da imagem e boot físico são resultados distintos. Nenhum deles deve ser declarado concluído sem evidência específica.
