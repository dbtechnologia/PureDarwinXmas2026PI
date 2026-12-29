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

# Plano de trabalho — Raspberry Pi BCM2837

O trabalho ativo é a migração PureDarwin 2026 para Pi 2 Model B v1.2, Pi 3 Model B e Pi 3 Model B+.

Ordem de execução:

1. **Base de build:** fixar fontes, aplicar patches limpos, gerar configuração XNU e compilar kernel/KC.
2. **Boot:** firmware, U-Boot, FDT, EFI loader, mapa de memória, UART e SD.
3. **Kernel/IOKit:** CPUIC, QA7/ARMCTRL, timer/FIQ, IPI, SMP, MMIO e DMA.
4. **Armazenamento:** SDHCI/SD host, filesystem e montagem da raiz.
5. **Periféricos comuns:** USB/DWC2, hubs, Ethernet e áudio.
6. **Periféricos opcionais/por placa:** CYW43438 no Pi 3B; CYW43455 e BCM4345C0 no Pi 3B+; ausência de rádio no Pi 2 v1.2; LAN9514 versus LAN7515/LAN7800; PWM/GPIO.
7. **Userland e frameworks:** ABI Darwin 25, dyld, libSystem, launchd e serviços necessários; validar Foundation, Objective-C runtime e AppKit oficiais quando a interface gráfica for habilitada.
8. **Aceitação:** build limpo e boot físico individual em cada um dos três modelos.

Cada etapa deve fechar as correlações entre fonte, header, configuração, build manifest, símbolos, FDT, provider IOKit e consumidor antes de avançar. Não repetir builds integrais para falhas estáticas já conhecidas.

A sequência com dependências, gates de aceitação e ordem de validação está em [<kbd>auditoria</kbd>](implementation-audit.md).
