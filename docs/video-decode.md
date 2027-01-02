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

# Vídeo: tela e H.264 pelo VideoCore

Etiquetas `TELA` e `VIDEO` do [<kbd>catálogo</kbd>](catalog.md). Um só caminho serve o Pi 2 Model B v1.2, o Pi 3 Model B e o Pi 3 Model B+: o bloco de vídeo é o mesmo, e o que muda entre as placas vem do FDT e do firmware.

## Como funciona

| Etapa | Parte | O que faz |
|---|---|---|
| 1 | Video Player | Lê o arquivo, separa som e imagem. O som comanda o tempo |
| 2 | `pdmmaldec` | Serviço que recebe H.264 por `/var/run/pdvideod.sock`, o protocolo do VideoToolbox do PureDarwin, e o entrega ao chip. Abre o chip como root e depois passa a rodar como `nobody` |
| 3 | `BCM2837VCHIQ` | Leva as mensagens MMAL ao firmware. Programas só entram pelo cliente do driver, e só como root, porque as mensagens carregam endereços de memória |
| 4 | Firmware | Decodifica (`vc.ril.video_decode`) |
| 5 | Video Player | Converte e ajusta a imagem ao tamanho da janela em três núcleos, com NEON, direto na memória que a tela mostra |
| 6 | `BCM2837Display` | Troca o quadro no retraço. O ponteiro fica em plano próprio |

## Quando o chip não atende

O Video Player passa sozinho para a CPU, sem parar o vídeo, quando o serviço não existe, recusa o arquivo ou para no meio. A barra de estado diz quem decodifica. O chip recebe H.264 de 8 bits, 4:2:0, até 1920 x 1088. Os outros formatos (HEVC, VP9, MPEG-4, AV1 e os demais do FFmpeg) são sempre da CPU. HEVC e VP9 em 1080p são pesados para a Cortex-A53.

O `h264_videotoolbox` do FFmpeg não serve aqui: ele exige um quadro para cada pacote, na ordem de decodificação, e o MMAL entrega os quadros mais tarde e na ordem de exibição. Por isso o Video Player fala com o serviço diretamente.

## Estado

| Parte | Compila | CI ou computador de montagem | Emulador | Placa |
|---|---|---|---|---|
| Driver de tela | sim | contas | ver [<kbd>testes</kbd>](qemu-boot-evidence.md) | falta |
| Video Player pela CPU | sim | reprodução, avanço, repetição e pausa | ver testes | falta |
| Serviço e protocolo | sim | com uma biblioteca no lugar do chip | o serviço encerra sem o chip | falta |
| H.264 pelo chip | sim | tamanho das mensagens MMAL conferido na compilação | não existe no emulador | **falta** |

A prova da placa vem da linha "Vídeo H.264" do relatório do cartão, que confere cada quadro do chip com o da CPU.

## O que um Pi 3 real já ensinou

Medido com o sistema XNU 7195 antigo, pelo mesmo decodificador do firmware (histórico do Git, `29d995c`, `d0c322a` e `09e658c`). Orienta esta versão, mas não prova que ela funciona.

| Medido na placa | Nesta versão |
|---|---|
| 720p a 113 quadros por segundo no chip, contra 93 na CPU | A medir |
| O chip não repete a CPU bit a bit: 0,064% dos pontos diferem em 1 | `pdvideotest` aceita diferença de 1. Mais que isso é `FALHOU` |
| Com linha de cache de 64 bytes, o fim de cada quadro vinha velho. O firmware usa 32 | `BCM2837VCHIQ` usa 32 |
| O chip avisa o fim do arquivo antes de entregar até 28 quadros | `pdmmaldec` encerra a sequência no próprio H.264 e só depois manda o aviso. Se ainda faltarem quadros, o relatório diz quantos |
| 1080p em tela cheia, com cópia e OpenGL: 142 de 300 quadros. Com o vídeo em uma camada do chip, sem cópia: 295 a 300 | O Video Player copia, sem OpenGL. 1080p em tela cheia só se confirma na placa. A camada do chip não está nesta versão |

Fora desta etapa: 3D e OpenGL pelo V3D ([<kbd>plano</kbd>](gpu-opengl-plan.md)), que ficam para a imagem seguinte, e o `AVPlayer` do AVFoundation, que no PureDarwin ainda não reproduz nada.

## Fontes

- Cliente VCHIQ e MMAL: [<kbd>raspberrypi/userland</kbd>](https://github.com/raspberrypi/userland), fixado por commit em `overlay/video/nix/pkgs/gpu/pdmmaldec.nix`, com a adaptação para Darwin em `rpi-userland-darwin.patch`.
- Protocolo do serviço: `src/Frameworks/VideoToolbox/pdvideod_proto.h` do PureDarwin.
- Driver VCHIQ: Linux, `vchiq_dev.c`, em `iokit/BCM2837VCHIQ/vchiq`.
- Codecs: FFmpeg 8.1.2, pela receita do PureDarwin, ajustado para a Cortex-A53.
