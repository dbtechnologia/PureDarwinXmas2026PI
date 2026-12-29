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

# Bluetooth host stack — Darwin 25 / Raspberry Pi BCM2837

O host stack é compartilhado pelas duas placas com rádio; o Pi 2 Model B v1.2 não possui Bluetooth onboard. Não criar stacks separados por placa.

## Camadas necessárias

1. HCI transport sobre o driver UART `BCM43430Bluetooth`.
2. HCI command/event handling e gestão de buffers.
3. L2CAP e SDP.
4. RFCOMM para serviços serializados.
5. HID para teclado e mouse.
6. BLE/GATT quando o controlador e os serviços necessários estiverem integrados.

## Contratos

- A interface kernel/userland precisa corresponder à ABI Darwin 25 e aos tipos/IOCTLs efetivamente exportados.
- O ciclo de vida de dispositivos, canais e sessões precisa ser simétrico em open/close e attach/detach.
- IRQ/UART não executa trabalho bloqueante; eventos são transferidos para contexto de thread.
- O stack deve tolerar ausência do controlador sem bloquear launchd ou a rede.
- Firmware e patch são escolhidos pela identificação real do chip: BCM43430A1 no Pi 3B e BCM4345C0 no Pi 3B+.

## Critérios de validação

Verificar HCI reset, scan, pareamento, reconexão, HID e desconexão em cada placa com rádio. Não considerar teste de transporte UART como validação completa do host stack.
