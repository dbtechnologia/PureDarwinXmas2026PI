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

# Wi-Fi — Raspberry Pi 3B e 3B+

## Hardware por placa

- **Pi 2 Model B v1.2:** não possui rádio Wi-Fi onboard; o driver não deve exigir nem bloquear o boot por ausência de SDIO Wi-Fi.
- **Pi 3 Model B:** CYW43438 / BCM43430, conectado por SDIO.
- **Pi 3 Model B+:** CYW43455, conectado por SDIO; usa firmware/NVRAM próprios da variante.

## Caminho de integração

1. O FDT descreve o host SDIO e a sequência de alimentação/reset do rádio.
2. O controlador SD detecta o cartão Wi-Fi quando presente.
3. `BCM43430Wifi` identifica o chip por ID e seleciona a sequência de inicialização e firmware correspondente.
4. O driver publica a interface de rede somente depois de firmware, NVRAM, CLM e SDPCM estarem operacionais.
5. A camada de rede Darwin 25 configura interface, associação WPA2 e DHCP.

O driver é um `IO80211Controller`: os menus, o `pdwifi` e a reconexão automática do PureDarwin falam com ele pelos pedidos Apple80211. Os arquivos do rádio ficam em `/Library/Firmware/brcm`, lidos depois de montar a raiz. `wifi=0` nos boot-args desliga o rádio.

O boot não pode depender do rádio nem assumir que todas as placas possuem rádio. A seleção do controlador SD e a montagem da raiz precisam continuar corretas quando o rádio estiver ausente.

## Validação

Testar Pi 3B e Pi 3B+ separadamente: identificação do chip, firmware correto, scan, associação, DHCP, tráfego bidirecional e estabilidade sob carga. Na Pi 2 v1.2, confirmar que a ausência do dispositivo não produz erro fatal nem espera indefinida.
