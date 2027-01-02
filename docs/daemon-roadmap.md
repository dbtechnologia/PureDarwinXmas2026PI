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

# Userland necessário ao PureDarwin Raspberry Pi

O userland deve ser compatível com Darwin 25/XNU 12377 e funcionar nos três modelos BCM2837 suportados.

A ordem é determinada pelo boot e pelas dependências:
1. launchd como PID 1 e montagem da raiz.
2. dyld, libSystem e interfaces Mach/syscall usadas pelos processos essenciais.
3. serviços de console, logging, device discovery e permissões.
4. configd e serviços de rede, respeitando a presença/ausência dos dispositivos por placa.
5. serviços de áudio, Bluetooth e interface gráfica somente depois de seus drivers e frameworks estarem integrados.

Cada serviço precisa ser reconstruído ou validado contra a ABI Darwin 25. Um teste de userland em emulador não comprova a operação de periféricos físicos.
