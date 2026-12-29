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

# Ethernet USB — LAN9514 e LAN7800

## Hardware por placa

- **Pi 2 Model B v1.2 e Pi 3 Model B:** LAN9514, com hub USB e função Ethernet SMSC9514 (USB 0424:ec00).
- **Pi 3 Model B+:** LAN7515 com função Ethernet LAN7800 (USB 0424:7800).

O DWC2 é o controlador USB comum. As duas funções Ethernet têm mapas de registradores e transportes distintos; não compartilhar a lógica específica do chip. A enumeração USB deve publicar o dispositivo correto antes de a personality Ethernet correspondente iniciar.

## Risco de transferência LAN9514

O caminho LAN9514 teve falhas históricas de transferência bulk sob carga. A investigação deve observar ZLP, NAK, estado do endpoint, recuperação STALL e contadores TX/RX. Não assumir que um teste curto de DHCP cobre transferências longas.

## Validação

- Pi 2 v1.2 e Pi 3B: enumeração LAN9514, link, DHCP, tráfego bidirecional e transferência longa repetida.
- Pi 3B+: enumeração LAN7800, PHY, link, duplex, pause flow control e transferência longa.
- Em todas: hot-unplug/recovery quando aplicável e ausência de bloqueio do boot se o cabo não estiver conectado.

## Estado

- **LAN7800:** está no Kernel Collection. No emulador, `en0` obtém DHCP e responde a `ping` de 56, 1400 e 462 bytes; 462 produz uma transferência de 512 bytes, que só termina com ZLP. No Pi 3B+ físico o chip enumerou, mas `en0` ainda não foi testada com estas correções.
- **LAN9514:** é um driver IOKit associado por VID/PID, como o LAN7800. Passa nos mesmos testes do emulador; nunca foi testada em placa.

## Contratos com o PureDarwin

- O kext precisa de `__PRIVATE_SPI__`, como `IOVirtIONet` e `PDE1000`. Sem ele os slots 2 a 5 da vtable de `IONetworkController` não têm método, e ativar a interface causa panic.
- `IOUSBPipe::Read`/`Write` são síncronos: a conclusão roda antes do retorno e recebe os bytes transferidos, não os que faltam.
- O buffer de RX tem exatamente um `BURST_CAP`, como no Linux: a transferência termina num pacote curto ou no buffer cheio.
