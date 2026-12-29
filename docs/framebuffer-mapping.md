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

# Framebuffer — Raspberry Pi BCM2837

O firmware Raspberry Pi inicializa o framebuffer antes de o XNU assumir o controle. O FDT e o mapa de memória entregues ao EFI loader precisam preservar endereço, tamanho, stride, formato de pixel e região reservada.

## Regras de mapeamento

- Não tratar memória do VideoCore como RAM geral.
- Não mapear a mesma região simultaneamente com atributos de cache incompatíveis.
- Conferir alinhamento, tamanho, stride e limites antes de expor o framebuffer ao IOKit/userland.
- A política de cache deve ser explícita e consistente entre o mapeamento do kernel e o mapeamento de usuário.
- Não assumir resolução ou tamanho fixo para Pi 2 v1.2, Pi 3B e Pi 3B+; usar os valores reais do firmware/FDT.

## Validação por placa

Testar boot com console serial, framebuffer visível, troca de resolução somente quando suportada, escrita sustentada e mapeamento de usuário. Comparar a imagem e os metadados reportados pelo driver em cada um dos três modelos.

## Desktop Argon

A imagem usa o desktop do próprio PureDarwin, sem camada nova: `launchd` inicia `org.puredarwin.argon`, que roda `/usr/libexec/argon-session`; o compositor `neuswc` abre o `IOGOPFramebuffer`, e `loginwindow`, Dock, barra de menus, Finder e Terminal são clientes AppKit.

- **Desenho pela CPU.** `/etc/neuswc.env` define `ARGON_GFX=cpu`, como no modelo do Tegra X1. O VideoCore IV não tem driver Darwin, então não há aceleração por GPU.
- **Superfícies.** `PDIOSurface.kext` entra no Kernel Collection depois do `IOGOPFramebuffer`.
- **Entrada.** Teclado e mouse chegam por `/dev/usb_hid_kbd` e `/dev/usb_hid_mouse`.
- **Bibliotecas Mesa e libdrm.** Estão na imagem porque os binários do PureDarwin são ligados a elas. Não aceleram nada no Pi nem substituem AppKit.
- **Fora da imagem.** Wine, Metal, Vulkan e GLFW, sem uso sem GPU. A raiz passa a 1536 MiB.
- **Memória.** Com o desktop aberto sobram cerca de 240 MB no emulador, sem swap.
- **Primeiro login.** A tela pede para criar a senha de `User`, digitada duas vezes. Os consoles entram como `user`, com `sudo` sem senha.

Evidência: QEMU `raspi3b` em 1920x1080, com `tools/qemu_boot_test.py --test desktop`. Falta a placa: resolução escolhida pelo firmware, velocidade e estabilidade.
