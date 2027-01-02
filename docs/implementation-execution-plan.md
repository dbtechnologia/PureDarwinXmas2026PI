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

# Plano mestre de execução, validação e release — PureDarwin 2026 Raspberry Pi

## 0. Regras que não podem ser violadas

- Produto ARM64: PureDarwin 2026.12.1 / Darwin 25.5.0 / XNU 12377.121.6 para Pi 2 Model B v1.2/v1.3, Pi 3 Model B e Pi 3 Model B+.
- Pi 2 v1.1 (BCM2836/ARMv7) exige trilha separada; não anunciar suporte ARM64 para essa revisão.
- Repositório único: dbtechnologia/PureDarwinXmas2026PI. Branch de trabalho: gpt/puredarwin-2026-migration.
- Preservar master e todas as fontes/implementações existentes. Não excluir nem renomear arquivos para simplificar o produto; fazer seleção condicional e manifest Pi-only.
- Dependências externas sempre pinadas por commit. Não atualizar upstream implicitamente.
- Um item só passa de pendente para concluído com evidência: build/artefato, teste automatizado e, quando envolver hardware, teste físico correspondente.
- CI verde não significa boot físico; QEMU genérico não valida periféricos BCM2837 reais; release experimental não é release estável.
- Não fazer merge da PR #1 nem publicar release estável sem autorização e gates completos.

## 1. Ordem lógica de implementação\n\n**Política transversal de reuso:** seguir [<kbd>matriz BSD/FreeBSD/fbsdkpi</kbd>](bsd-reuse-matrix.md). BSD TCP/IP/VFS/POSIX, IOStorageFamily/ext4, IOUSB class drivers, IO80211Family e serviços Darwin existentes são consumidores/infraestrutura já disponíveis. O esforço é selecionar, adaptar os buses BCM2837 e validar a integração; não reimplementar essas camadas.

### Fase 1 — Baseline reproduzível e integridade
1. Fixar SHA da branch, commits upstream, firmware, DTBs, U-Boot, xnu-loader, patches, toolchain e configuração.
2. Produzir manifest de build e SHA-256 de cada artefato.
3. Confirmar que o build não modifica nem remove arquivos-fonte do produto; validar checkout limpo e diretórios de saída confinados a build/.
4. Corrigir documentação contraditória: estado de cada driver deve distinguir fonte existente, bundle compilado, bundle instalado, matching IOKit, operação em VM e operação física.
5. Manter inventário de arquivos e commits; comparar status para garantir zero remoções novas.

Gate: build limpo reproduzível e inventário de origem preservado.

### Fase 2 — Boot EFI/FDT/XNU no Pi 3B+
1. Reproduzir exatamente a imagem e o DTB testados; registrar hashes e configuração.
2. Capturar UART 115200 8-N-1 nos GPIO14/15 (AUX mini-UART, alias serial0); manter PL011 serial1 para Bluetooth.
3. Confirmar a sequência GOP, boot_args, relocation do mapa EFI, ExitBootServices e handoff ARM64.
4. Emitir marcadores de entrada/saída após FDT flatten, PE_init_platform, machine_startup, CPU/SMP, timer/IRQ, DeviceTreeSupport e matching.
5. Reconciliar /memory/reg, reserved-memory, EFI descriptors, physBase/memSize, janela XNU, page zero/spin table, framebuffer e VideoCore carveouts.
6. Explicar a diferença entre RAM física/DTB e DRAM extent entregue ao XNU. Não ajustar tamanhos por tentativa.
7. Tratar ausência de MCFG como informação ACPI, não como falha presumida em plataforma FDT.
8. Validar a sequência em reboot frio/quente e sem dispositivos USB externos.

Gate: XNU passa o ponto de parada, inicia machine/platform expert e publica console/IOKit inicial sem panic ou deadlock.

### Fase 3 — CPU, SMP, interrupções, timer e MMIO
1. Auditar contratos XNU 12377 para IOPlatformExpert, IODeviceTreeSupport, IOInterruptController e PDArmCPU.
2. Fechar QA7 LocalIntc, ARMCTRL cascata, timer genérico, IRQ/FIQ, IPI/mailboxes, MPIDR, afinidade e spin table.
3. Verificar registro/enable/dispatch/disable/synchronize/unregister e rollback/stop/restart de todos os controladores.
4. Auditar reg/ranges, alinhamento, width, endianess, atributos MMIO e conversão bus-to-physical.
5. Executar stress de SMP, timer e IRQ concorrente, inclusive falha parcial de start/stop.

Gate: quatro Cortex-A53 ativos e estáveis, interrupções sem perda/duplicação e teardown sem callbacks em objetos liberados.

### Fase 4 — SD/SDIO e root filesystem
1. Garantir um único provider SD host por nó FDT e separar SD de boot do SDIO de rádio.
2. Validar Arasan/SDHCI, clocks, divisores, reset, PIO/DMA, CRC, timeout e recovery.
3. Validar IOBlockStorageDevice → IOStorageFamily → partição → ext4 → root mount.
4. Testar leitura/escrita, flush, journal, reboot e cartões distintos.
5. Validar SDIO CMD52/CMD53, IRQ, power/reset e ownership para CYW43438/CYW43455.

Gate: root Darwin monta sem intervenção do loader, serviços essenciais iniciam e o sistema sobrevive a ciclos de reboot.

### Fase 5 — USB DWC2 e IOUSBFamily
1. Validar bundle BCM2837DWC2, CMake, Info.plist, personalities, dependências e inclusão na Kernel Collection.
2. Usar o contrato real da revisão PureDarwin pinada: BCM2837USBController herda IOUSBController síncrono; não substituir pelo IOUSBControllerV2 histórico.
3. Validar DWC2 MMIO, reset, PHY, clocks, IRQ, FIFO, DMA, cache, canais e limites físicos.
4. Fechar control/bulk/interrupt, endpoints, toggles, NAK/NYET, STALL, ZLP, timeout, split, cancelamento, reset e recovery.
5. Manter um único dono da enumeração e endereços USB; validar root hub e hubs encadeados.
6. Integrar class drivers HID/composite e testar teclado, mouse, hub e armazenamento.
7. Não anunciar async parked-IN ou isochronous até haver implementação e testes que correspondam ao contrato síncrono efetivo.

Gate: dispositivos USB genéricos enumeram e transferem dados; hot-plug/unplug e falha de periférico não derrubam o boot.

### Fase 6 — Ethernet e serviços BSD/rede
1. Pi 2 v1.2/v1.3 e Pi 3B: priorizar FreeBSD `smsc` via fbsdkpi USB para LAN9514; comparar cobertura/quirks com SMSC9514USBTransport existente.
2. Pi 3B+: topologia LAN7515 completa, hubs 0424:2514 e função LAN7800 0424:7800; avaliar FreeBSD `smsc` e LinuxKPI `lan78xx` por ID e funcionalidade antes de manter caminho local.
3. Validar VID/PID/interface, MAC/OTP/mailbox, PHY/MDIO, autonegociação, duplex, flow control, RX/TX, filtros e recovery.
4. Entregar NIC a IONetworkingFamily/IOEthernetController (ou wrapper fbsdkpi); XNU já fornece BSD ifnet/TCP/IP/sockets/routing. Validar configd, DHCP, DNS e sshd sem implementar uma segunda pilha.
5. Executar DHCP, tráfego bidirecional, checksum/MTU, stress prolongado, perda de link e reconexão.

Gate: rede cabeada estável em cada família de hardware, sem travar bulk USB nem impedir boot sem cabo.

### Fase 7 — Wi-Fi e Bluetooth
1. Reutilizar IO80211Family + FreeBSD net80211/LinuxKPI/fbsdkpi; avaliar brcmfmac para CYW43438/CYW43455. Fechar SDIO, power/reset, firmware, NVRAM, CLM, MAC e dados regulatórios.
2. Usar a supplicant/stack WPA2 e ferramentas PureDarwin já integradas ao net80211; validar scan, associação, DHCP, DNS, reconnect, roaming e throughput.
3. Reutilizar stacks HCI/L2CAP/SDP/RFCOMM e daemons BSD/PureDarwin; adaptar somente PL011, H4, BT_ON, RTS/CTS e firmware por BCM43430A1/BCM4345C0.
4. Integrar protocolos/daemons existentes, completar BLE/GATT, pareamento e reconnect; não escrever uma pilha Bluetooth nova.
5. Testar a ausência de rádios no Pi 2 sem bloquear inicialização.

Gate: testes de protocolo e tráfego em QEMU com controlador simulado quando aplicável; firmware, RF, antena e estabilidade obrigatoriamente testados em placa.

### Fase 8 — DMA, GPIO, PWM e áudio
1. Fechar ownership DMA, canais, IRQ, cache coherency, alinhamento e máscaras.
2. Fechar GPIO mux/pulls/IRQ e serialização dos registradores.
3. Selecionar PWM/GPIO pelo FDT/revisão, inclusive GPIO45 no Pi 2 e GPIO41 nas Pi 3.
4. Integrar clock manager e shutdown seguro.
5. Integrar BCM2837PWMAudio à IOAudioFamily e validar buffers, formatos, canais, sample rates, underrun e volume.

Gate: stress DMA sem corrupção, GPIO sem conflito e áudio real em cada placa compatível.

### Fase 9 — Framebuffer, VCHIQ, VideoCore e V3D
1. Validar GOP framebuffer, stride, formato, tamanho, cacheability e mapeamentos.
2. Integrar mailbox/VCHIQ: slots, doorbells, pagelists, IRQ, DMA, cache, user client e teardown.
3. Validar VideoCore firmware e ownership de memória compartilhada.
4. Integrar V3D: power, MMIO, IRQ, ASB, buffer objects, validação de comandos, sincronização e isolamento.
5. Separar teste de modelo QEMU (plumbing/driver logic) de verdade de hardware; modelo local é stand-in, não prova hardware.
6. Integrar decodificação de vídeo apenas após ABI/firmware e testes comprovados.

Gate: framebuffer estável; VCHIQ operacional; V3D demonstrado com workload real em hardware antes de anunciar aceleração.

### Fase 10 — Userland Darwin e serviços
1. Validar ABI Mach/syscalls, dyld, libSystem, objc4, CoreFoundation e Foundation.
2. Integrar launchd PID 1, XPC, configd, logging, shell, certificados, timezone e serviços.
3. Integrar storage, rede, time, áudio e Bluetooth, respeitando dispositivos opcionais.
4. Testar spawn/exec, pthreads, Mach IPC, kqueue, mmap/VM, filesystem, pressão de memória, jetsam e processos longos.
5. Garantir compatibilidade de versão entre XNU, KC, KEXTs, dylibs e userland Darwin 25.

Gate: boot até login/shell, serviços essenciais estáveis e bateria de smoke/regression tests aprovada.

### Fase 11 — CoreGraphics, CoreText, QuartzCore e AppKit
1. Integrar as derivações ARM64 genéricas pdArm64, nunca a variante MSM.
2. Instalar a closure CoreFoundation/Foundation/objc4/libSystem/Onyx2D/CoreGraphics/CoreText/QuartzCore/ApplicationServices/CoreServices/Carbon/fonts.
3. Validar IOGOPFramebuffer como IOFramebuffer e entrada IOHIDManager.
4. Integrar WindowServer, Wayland, neuswc/neuwld e backend Darwin framebuffer/input.
5. Rodar appkit-ff, cg-ff e frameworks-ff.
6. Testar NSApplication, NSWindow, NSView, fontes, texto, menus, eventos, clipboard, teclado/mouse e encerramento.
7. Testar pressão de memória e sessão gráfica em 1 GiB.

Estado em 28-12-2026: passos 1 a 4 feitos com o desktop Argon do PureDarwin. Em QEMU, login, Dock e Terminal desenham e recebem teclado e mouse; veja [<kbd>framebuffer</kbd>](framebuffer-mapping.md). Faltam os passos 5 e 6 completos e a placa.

Gate: aplicação AppKit real abre, desenha, recebe entrada e fecha no framebuffer físico.

### Fase 12 — Matriz de hardware e release
1. Pi 3B+ primeiro; depois Pi 3B (BCM2837 e B0) e Pi 2 v1.2/v1.3.
2. Pi 2 v1.1 só após trilha ARMv7 separada, kernel/toolchain/loader/userland próprios.
3. Para cada placa: boot, SMP, root, SD, USB/HID/storage, Ethernet, rádio presente, áudio, framebuffer, reboot, stress e recovery.
4. Executar build limpo duas vezes e comparar manifests/checksums relevantes.
5. Publicar logs UART, relatórios QEMU, resultados de hardware, matriz de compatibilidade e known issues.
6. Criar release candidate experimental; promover para estável somente após todos os gates.
7. Não fazer merge da PR #1 sem autorização.

## 2. Estratégia de VM/QEMU — o que pode e não pode ser validado

O QEMU upstream oferece a máquina raspi3b (Raspberry Pi 3 Model B, Cortex-A53, 1 GiB) e documenta modelos para interrupt controller, DMA, CPRMAN, System Timer, GPIO, AUX UART/PL011, framebuffer, USB host/DWC2, SD/MMC, thermal, mailbox e VideoCore property; PWM consta como ausente. Isso é uma base útil para testar partes do SoC, mas não é uma emulação exata do Pi 3B+ BCM2837B0/LAN7515 e não cobre o PWM real. O teste da imagem atual é tools/qemu_boot_test.py, que inicia nos três modelos o arquivo gerado por tools/build_puredarwin2026_rpi3_boot.sh. Os testes antigos do XNU 7195 (Bluetooth, HID, jetsam, threads) foram concluídos e retirados em 2026-12-29; continuam no histórico do Git. Resultados em QEMU não demonstram, por si, o funcionamento em uma placa física. Referências: [<kbd>QEMU raspi</kbd>](https://www.qemu.org/docs/master/system/arm/raspi.html) e [<kbd>QEMU Arm</kbd>](https://www.qemu.org/docs/master/system/target-arm.html).

Antes de ligar testes QEMU ao CI, verificar e documentar:
- versão e máquina QEMU exatas; raspi3b vs virt;
- firmware/UEFI, boot chain e FDT suportados pela máquina;
- se a imagem atual inclui rootfs, kernel/KC e console apropriados para o harness;
- dispositivos simulados e diferenças para hardware físico;
- comandos de teste, condições de sucesso, timeout, logs e artefatos.

Não usar virt como prova de BCM2837 MMIO. virt é útil para testar userland/kernel ARM64 genérico quando existe uma imagem/boot path compatível, mas não emula QA7, DWC2, LAN7515, VideoCore ou GPIO BCM2837. Usar raspi3b para validar os dispositivos que o modelo implementa, registrando as lacunas; não inferir comportamento Pi 3B+ LAN7515 a partir de uma máquina Pi 3B. PWM não pode ser validado nesse modelo porque consta como ausente na documentação QEMU. O modelo V3D local é explicitamente um stand-in e não prova a precisão do hardware.

O loop obrigatório, por cada suíte compatível, é:
1. build limpo e artefato identificado por SHA;
2. executar teste QEMU com timeout e log;
3. classificar falha (boot, kernel, IOKit, userland, driver ou modelo);
4. corrigir a causa, sem ocultar o teste;
5. repetir a suíte que falhou e as regressões relacionadas;
6. executar novamente a suíte completa;
7. só então marcar o gate de VM como aprovado.
Depois, executar os gates físicos correspondentes. Não declarar uma suíte como rodada se a imagem/arquitetura/harness não for compatível.

## 3. Matriz de evidência

Cada componente deve ter os seguintes campos no relatório:
- fonte existente (sim/não);
- selecionado no build (sim/não);
- bundle/arquivo instalado (sim/não);
- presente na Kernel Collection (sim/não/n.a.);
- matching IOKit comprovado (sim/não);
- teste unitário/host (resultado);
- QEMU (pass/fail/not applicable + máquina/versão);
- hardware (modelo/revisão + pass/fail/not tested);
- log/artefato SHA e link;
- limitações conhecidas.

## 4. Acompanhamento de integração QEMU

`tools/qemu_boot_test.py` inicializa o artefato exato da CI em QEMU `raspi3b`, com critérios de kernel, raiz, launchd, shell, quatro CPUs, gravação e reboot; resultados e limites em [<kbd>evidência de boot em QEMU</kbd>](qemu-boot-evidence.md). O trabalho foi rastreado em [<kbd>issue #3</kbd>](https://github.com/dbtechnologia/PureDarwinXmas2026PI/issues/3). A issue só pode ser fechada depois de executar o artefato exato, com versão/máquina pinadas, logs e critérios de boot/root/userland aprovados.

## 5. Estado inicial da rodada anterior

Superado em 28-12-2026 pela [<kbd>evidência de boot em QEMU</kbd>](qemu-boot-evidence.md): os gates das fases 2, 3 e 4 passam em QEMU, a fase 5 com hub, teclado, mouse e LAN7800 emulado, e a fase 11 em parte. No Pi 3B+ físico passam boot, raiz, quatro CPUs e teclado.

- O build #784 aprovou geração da imagem bootstrap; não é validação VM nem física.
- A captura física do Pi 3B+ termina após MCFG: not found in ACPI; isso não identifica a causa e não prova o handoff concluído.
- A captura mais recente indica DRAM extent 0x38000000 (896 MiB); comparar com DTB 1 GiB, reservas e EFI map.
- O fluxo atual de GitHub Actions tem static-contracts e bcm2837-bootstrap-build; ainda não contém um job de boot QEMU do artefato atual.
- Os scripts QEMU presentes têm dependências/imagens específicas; a compatibilidade com a imagem bootstrap atual ainda não foi demonstrada.
- Não há evidência de boot completo, root mount, IOKit USB funcional, rede, rádio, áudio, VCHIQ/V3D ou AppKit nesta imagem.
