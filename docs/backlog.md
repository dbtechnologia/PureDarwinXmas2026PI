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
  <kbd><b>Pendências</b></kbd>
</p>
<!-- /cabecalho -->

# Pendências integrais — PureDarwin 2026 / BCM2837

Este backlog substitui a lista resumida. A ordem é por dependência: boot e providers fundamentais primeiro; consumidores e serviços depois; interface gráfica e aceitação por último. Não marcar item como concluído apenas por existir fonte na árvore.

## Situação em 28-12-2026

A imagem inicializa até o shell root em QEMU `raspi3b` (veja [<kbd>evidência de boot em QEMU</kbd>](qemu-boot-evidence.md)). Itens marcados `[x]` têm teste automático em QEMU; **nenhum item tem teste físico**, e a regra de conclusão do plano continua exigindo-o. A prioridade passa a ser o boot no Pi 3B+ real e, em seguida, a Ethernet.

## A. Boot, firmware e identidade
- O Pi 2 Model B v1.0/v1.1 (BCM2836, 32 bits) está fora do alvo deste projeto.
- [ ] Validar Pi 2 Model B v1.3 (BCM2837B0) usando o DTB Pi 2B e confirmar clock/thermal via FDT/firmware.
- [ ] Validar Pi 3 Model B com BCM2837 e BCM2837B0; não assumir um único SoC para todos os lotes.
- [x] Confirmar que a imagem contém `bcm2710-rpi-2-b.dtb`, `bcm2710-rpi-3-b.dtb` e `bcm2710-rpi-3-b-plus.dtb`, com leitura de volta da partição FAT.
- [ ] Testar FDT real, U-Boot EFI e xnu-loader em Pi 2 v1.2/v1.3, Pi 3B e Pi 3B+.
- [ ] Confirmar mapa EFI, página zero/spin table, `physBase/memSize`, reserved-memory, framebuffer e memória VideoCore.
- [x] Resolver endereços MMIO de barramento de uma célula pelo FDT (QEMU). Janelas DMA continuam dependendo de teste físico.
- [x] Gerar manifest/hash de todos os artefatos pinados e produzidos.
- [x] Reboot e power-off pelo watchdog (QEMU).
- [ ] `HORA`: guardar a última hora conhecida no cartão, para a partida sem rede não voltar a 1970. Escrito; falta o teste no emulador e na placa.
- [ ] `RELOGIO`: pedir ao firmware a velocidade máxima do processador e mostrar temperatura, velocidade e alimentação. Escrito e compilado; falta o teste no emulador e na placa.
- [ ] `ACASO`: semente do kernel vinda do gerador de números aleatórios da placa. Escrito e compilado; falta o teste no emulador e na placa.

- [ ] `USB`: `GAHBCFG` no valor da Broadcom e fila de recepção de 774 palavras. Escrito em 2027-01-02; só a placa mostra o efeito ([<kbd>auditoria, 9.19</kbd>](implementation-audit.md)).

## B. XNU, IOKit, CPU e interrupções
- [x] Auditar aplicação dos patches XNU/IOKit na árvore XNU 12377.
- [x] QA7, ARMCTRL cascata, timer/FIQ, IPI, MPIDR e SMP de quatro CPUs (QEMU).
- [ ] Validar registro/enable/dispatch/disable/synchronize/unregister/rollback dos CPUICs.
- [ ] Auditar lifecycle e matching de cada provider/personality e todos os recursos MMIO.
- [ ] Testar SMP/IRQ concorrente e teardown físico nas quatro revisões/placas.

## C. SD, SDIO e raiz
- [ ] Confirmar um único host SD provider por nó FDT; separar SD boot de SDIO Wi-Fi.
- [ ] Fechar SDHCI, clocks, divisores, reset, PIO/DMA, timeouts e recovery.
- [x] (QEMU, pelo SDHOST) Fechar controller → IOStorageFamily → IOMedia/partição → ext4/Ext4FileSystemDriver → root mount; reutilizar as famílias/filesystem existentes, sem reimplementar ext4 ou VFS.
- [ ] Validar SDIO CMD52/CMD53, IRQ, power/reset e identificação dos dois rádios.
- [ ] Testar leitura/escrita, journal, flush e reboot nos três modelos.

## D. USB e Ethernet

**Atualização de 28-12-2026:** em QEMU o KEXT carrega, casa com o nó `usb`, enumera hub e dispositivos, e um teclado HID digita no console. No Pi 3B+ físico, os dois hubs do LAN7515 enumeraram e o LAN7800 não; a espera por conexão tardia foi corrigida e aguarda novo teste. LAN9514 segue sem nenhum teste.

**Estado anterior:** a composição do KEXT separado `BCM2837DWC2` e sua inclusão no build/Kernel Collection passaram pela validação de build #784. Isso prova compilação da imagem bootstrap, não matching IOKit, enumeração, tráfego nem recovery. A ponte ativa usa `BCM2837USBController : IOUSBController` síncrono conforme a API PureDarwin pinada; `BCM2837USBHostController : IOUSBControllerV2` é histórico e não é o contrato ativo. Todos os gates funcionais e físicos abaixo continuam abertos.
- [x] (QEMU) Validar em execução o KEXT BCM2837DWC2 já selecionado no build, com BCM2837USBController/IOUSBController síncrono e matching FDT.
- [ ] Fechar reset, FIFO, DMA, IRQ, hub, enumeração, endpoints, split, async IN, cancelamento, timeout, ZLP/NAK/STALL e recovery.
- [ ] Selecionar e validar IOUSBFamily, IOUSBHIDDriver, IOUSBCompositeDriver, AppleUSBMergeNub e IOUSBMassStorageClass existentes na KC/imagem; não reimplementar classes USB.
- [ ] Integrar e validar o driver FreeBSD `smsc` via fbsdkpi USB para LAN9514 + SMSC9514USBTransport (manter transporte local somente onde o contrato fbsdkpi não cobrir).
- [ ] Resolver LAN7800 (Pi 3B+) por auditoria de cobertura FreeBSD `smsc`/LinuxKPI `lan78xx`; preferir driver upstream via fbsdkpi e manter o driver local apenas se a cobertura for incompleta.
- [ ] Conectar NICs a IONetworkingFamily/BSD e validar configd/DHCP/DNS/sshd; TCP/IP, sockets, routing e VFS já são fornecidos pelo XNU/PureDarwin, não reimplementá-los.
- [ ] Testar HID, hub, armazenamento, rede e stress USB em hardware.

## E. Wi-Fi e Bluetooth
- [ ] Integrar Wi-Fi Cypress pelo caminho IO80211Family + FreeBSD net80211/LinuxKPI/fbsdkpi (avaliar brcmfmac) e ligar ao host SDIO correto; não criar stack 802.11/WPA paralela.
- [ ] Validar firmware/NVRAM/CLM/MAC/regulatory data para CYW43438 e CYW43455.
- [ ] Fechar scan, WPA2 association, DHCP, reconnect e tráfego sustentado.
- [ ] Integrar BCM43430Bluetooth, PL011/H4, BT_ON, RTS/CTS e firmware/patch por chip.
- [ ] Reutilizar stacks/protocolos HCI/L2CAP/SDP/RFCOMM/HID/BLE-GATT e daemons BSD/PureDarwin; adaptar PL011/H4, BT_ON, RTS/CTS e firmware por chip.
- [ ] Testar ausência de rádio no Pi 2 sem bloqueio do boot.

## F. GPIO, DMA, PWM e áudio
- [ ] Adaptar provider BCM2837DMA aos contratos IOKit/XNU; reutilizar rotinas/semântica DMA existentes no BSD quando compatíveis, fechando lifecycle, IRQ, cache, alinhamento e limites.
- [ ] Adaptar GPIO BCM2837 ao provider IOKit usando a semântica e os drivers bcm2835 do FreeBSD como referência; fechar mux/pulls/interrupts e serialização.
- [ ] Integrar PWM clock manager, GPIO mux e shutdown seguro.
- [ ] Integrar BCM2837PWMAudio à IOAudioFamily e imagem.
- [ ] Validar PWM1/GPIO45 no Pi 2 v1.2 e GPIO41 nas Pi 3.
- [ ] Testar áudio físico, DMA, canais, sample rates e teardown.

## G. Framebuffer, VideoCore, VCHIQ e V3D
- [ ] Validar GOP framebuffer, stride, formato, tamanho, cacheability e mapeamentos kernel/user.
- [ ] Reutilizar protocolo e implementação VCHIQ do ecossistema Linux/Raspberry Pi, com glue IOKit para mailbox/slots/pagelists/DMA/cache/IRQ e user client.
- [ ] Reutilizar VC4/V3D DRM e validadores upstream; integrar por LinuxKPI/fbsdkpi se suportado ou manter glue IOKit BCM2837 para power/MMIO/IRQ/ASB/buffer objects/sync.
- [ ] Validar isolamento e limites DMA dos user clients.
- [ ] Integrar vídeo/decodificação somente com firmware, ABI e testes fechados.
- [ ] Provar aceleração em hardware; software rendering não conta como V3D.

## H. Userland e AppKit
- [x] dyld, libSystem, launchd, notifyd e configd em execução (QEMU).
- [ ] Validar objc4, Foundation e XPC na imagem final Darwin 25.
- [ ] Integrar serviços de rede, storage, time, audio e Bluetooth respeitando hardware opcional.
- [x] Usar e expor as derivações genéricas `pdArm64.appkit`, `pdArm64.quartzcore`, `pdArm64.coregraphics`, `pdArm64.coretext`, `pdArm64.windowserver`, `pdArm64.neuswc` e `pdArm64.neuwld`; não usar `appkitMsmArm64Build` no BCM2837.
- [x] Instalar a closure CoreFoundation/Foundation/objc4/libSystem/Onyx2D/CoreGraphics/CoreText/QuartzCore/ApplicationServices/CoreServices/Carbon/fonts/Wayland/WindowServer/compositor.
- [x] Configurar `neuswc` com backend Darwin framebuffer/input (QEMU; falta a placa) e validar `IOGOPFramebuffer` como `IOFramebuffer`, mais IOHIDManager.
- [ ] Rodar `appkit-ff`, `cg-ff` e `frameworks-ff` na imagem Pi e corrigir símbolos/ABI ausentes.
- [ ] Testar NSApplication/NSWindow/NSView, texto/fontes/eventos/menus/pasteboard, teclado/mouse e fechamento no GOP real.
- [ ] Validar memória/pressão em 1 GB e processos de longa duração.

## I. Aceitação e release
- [ ] Build limpo, artefatos e checksums reproduzíveis.
- [ ] Confirmar KEXTs instalados/carregados, matching, dependências e ausência de bundles de outros SoCs.
- [ ] Testar boot completo e root mount nas três placas.
- [ ] Testar USB/HID, LAN, Wi-Fi/BT presentes, áudio, framebuffer e AppKit por placa.
- [ ] Testar stress, recovery, reboot, power-off e falha de dispositivos opcionais.
- [ ] Publicar matriz de compatibilidade com logs e evidências.
- [ ] Não fazer merge em master sem autorização. A PR #1 foi mesclada com autorização em 28-12-2026.

## Estratégia obrigatória de reuso BSD/FreeBSD\n- A matriz técnica completa está em [<kbd>bsd-reuse-matrix.md</kbd>](bsd-reuse-matrix.md).\n- Não reimplementar BSD TCP/IP, VFS, sockets, routing, POSIX, ext4, IOStorageFamily, IOUSBFamily ou class drivers já presentes no PureDarwin.\n- Usar fbsdkpi para drivers FreeBSD/Linux nos buses que seus wrappers suportam; DWC2 host, SDHCI/SDIO e MMIO BCM2837 ainda exigem provider/plataforma IOKit.\n- Priorizar FreeBSD `dwcotg` e `smsc` (há configuração arm64 Broadcom específica para RPi3) antes de duplicar o host/ethernet local.\n\n## Evidência atual
- GitHub Actions #784 aprovou a geração da imagem bootstrap e os contratos estáticos; não prova boot físico, root mount, matching IOKit nem funcionamento de periféricos.
- A fotografia física do Pi 3B+ mostra o kernel/FDT avançando até `MCFG: not found in ACPI`; a causa da interrupção não foi identificada. A ausência de MCFG não é, isoladamente, erro nesta plataforma FDT.
- A captura mais recente mostra DRAM extent 0x38000000 (896 MiB); ainda é necessário reconciliar com o 1 GiB do DTB e o mapa EFI/reservas.
- A CI inicializa o artefato em QEMU `raspi3b` com `tools/qemu_boot_test.py`. Os outros scripts QEMU do repositório ainda usam imagens próprias e não foram ligados a esse build.
- Plano de execução por fases, loop VM→correção→regressão→VM e critérios de release: [<kbd>plano mestre</kbd>](implementation-execution-plan.md).
- Consulte [<kbd>auditoria</kbd>](implementation-audit.md).
