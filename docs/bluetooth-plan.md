<!-- cabecalho -->
<p align="center">
  <a href="../README.md"><img src="../assets/docs/banner.png" width="100%" alt="Hexley e as sete listras do PureDarwin 2026 para Raspberry Pi 2, 3 e 3B+"></a>
</p>
<p align="center"><a href="../README.md">Início</a> · <a href="catalog.md">Catálogo</a> · <a href="implementation-audit.md">Auditoria</a> · <a href="device-support.md">Placas</a> · <a href="qemu-boot-evidence.md">Testes</a> · <a href="../architecture.md">Arquitetura</a> · <a href="backlog.md">Pendências</a></p>
<!-- /cabecalho -->

# Bluetooth — Raspberry Pi 3B e 3B+

## Hardware por placa

- **Pi 2 Model B v1.2:** sem Bluetooth onboard; o serviço deve permanecer ausente sem bloquear o boot.
- **Pi 3 Model B:** BCM43430A1 / CYW43438.
- **Pi 3 Model B+:** BCM4345C0 / CYW43455; RTS/CTS utiliza GPIO30/31.

## Transporte e driver

`BCM43430Bluetooth` usa PL011 e o sinal BT_ON do expander de firmware. O FDT deve fornecer o nó `bt-uart`; a personality não deve ser instanciada se o nó não existir. O driver identifica o LMP subversion antes de escolher o patch HCD. Na Pi 3B+ deve configurar o fluxo RTS/CTS conforme o FDT/compatible da placa.

## Integração do host stack

O driver é uma subclasse de `PDUSBBluetooth` e troca só o transporte, da USB para a UART. O `pdbluetoothd` do PureDarwin fala com ele pela mesma interface HCI (`PDBluetoothHCI.h`) dos adaptadores USB, e os menus falam com o `pdbluetoothd`. A pilha é só Bluetooth LE. A pilha NetBSD (`netbt`) dos testes `tools/bt_*_qemu_test.sh` é do XNU anterior e não entra nesta imagem. `bt=0` nos boot-args desliga o rádio.

## Validação

Pi 3B e Pi 3B+: power-cycle, identificação ROM, patch correto, baud rate, fluxo UART, HCI reset, scan e tráfego. Validar teclado/mouse e pareamento separadamente. Pi 2 v1.2: ausência do nó Bluetooth deve ser tratada como hardware opcional ausente.
