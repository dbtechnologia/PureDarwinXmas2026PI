# Auditoria integral de implementação — PureDarwin 2026 BCM2837

## Resultado executivo

O repositório já contém um caminho experimental de boot e um conjunto grande de fontes de drivers. Isso não equivale a um sistema completo: a imagem produzida pelo script atual é uma **imagem bootstrap mínima**. O script integra ao bundle `PDArmPlatformExpert` somente o bus BCM2837, QA7 LocalIntc, ARMCTRL, mailbox e SDHCI/SD. Os outros drivers existentes na árvore não são copiados por esse pipeline, compilados como bundles próprios, incluídos na imagem ou comprovados por testes de hardware.

A ordem correta é integrar os providers de hardware primeiro, depois seus consumidores, frameworks e serviços. Ativar todos os fontes de uma vez sem resolver CMake, personalities, dependências de bundle, ABI, DMA e teardown pode produzir um Kernel Collection que compila, mas falha ao iniciar ou deixa dispositivos sem provider.

## Escopo de produto e matriz de revisões

O pedido de suporte a “Raspberry Pi 2” precisa ser interpretado por revisão de placa, não como um único alvo de CPU. A documentação oficial da Raspberry Pi confirma três gerações de SoC no Model B: BCM2836/Cortex-A7 ARMv7 nas primeiras placas, BCM2837/Cortex-A53 ARM64 na revisão 1.2 e BCM2837B0/Cortex-A53 ARM64 na revisão 1.3. O Pi 3B também existe em lotes BCM2837 e BCM2837B0; o Pi 3B+ usa BCM2837B0.

| Modelo/revisão | SoC/CPU | USB/Ethernet cabeada | Rádio onboard | Estado deste branch |
|---|---|---|---|---|
| Pi 2 Model B v1.1 | BCM2836 / Cortex-A7 / ARMv7 | DWC2 + LAN9514 | Não | Fora do kernel ARM64 atual; requer kernel/build ARMv7 dedicado |
| Pi 2 Model B v1.2 | BCM2837 / Cortex-A53 / ARM64 | DWC2 + LAN9514 | Não | Alvo ARM64 declarado; hardware não validado |
| Pi 2 Model B v1.3 | BCM2837B0 / Cortex-A53 / ARM64 | DWC2 + LAN9514 | Não | Revisão ainda precisa de matching FDT explícito e teste |
| Pi 3 Model B (lotes iniciais) | BCM2837 / Cortex-A53 / ARM64 | DWC2 + LAN9514 | CYW43438 / BCM43430A1 | Alvo ARM64; hardware não validado |
| Pi 3 Model B (lotes posteriores) | BCM2837B0 / Cortex-A53 / ARM64 | DWC2 + LAN9514 | CYW43438 / BCM43430A1 | Validar FDT, clock e matching por revisão |
| Pi 3 Model B+ | BCM2837B0 / Cortex-A53 / ARM64 | DWC2 + LAN7515/LAN7800 | CYW43455 / BCM4345C0 | Alvo ARM64; hardware não validado |

Para entregar “Pi 2” sem qualificador de revisão, o produto final também precisa da trilha ARMv7 para v1.1. Não se deve tentar inicializar BCM2836 com o kernel ARM64 atual. O caminho ARM64 permanece compartilhado entre BCM2837 e BCM2837B0; o FDT e os identificadores de placa/revisão escolhem as diferenças. Não inferir rádio, clock, GPIO ou LAN somente pelo nome do SoC.

## Estado por camada

Legenda:
- **Base integrada:** fonte é incorporado ao build atual, mas ainda exige validação funcional/hardware.
- **Fonte local, fora do produto:** há código no repositório, mas o script de produção não o integra.
- **Dependência ausente/aberta:** falta fechar API, bundle, serviço, firmware ou backend.
- **Não validado:** não há evidência de teste físico nesta branch.

### 1. Firmware, boot EFI, memória e identidade da placa

**Base integrada:** firmware Raspberry Pi, U-Boot ARM64, xnu-loader EFI e FDT real são pinados. O script verifica revisões, patches, a reserva da página zero/spin table e a janela de RAM EFI. A imagem bootstrap passou em builds anteriores; o run mais recente deve ser acompanhado separadamente.

**Falta:**
- Repetir boot em Pi 2 v1.2, Pi 3B e Pi 3B+ usando seus próprios FDTs e registrar logs UART completos.
- Comparar `/memory`, `reserved-memory`, aliases, clocks, release addresses SMP, UART, SD, USB, mailbox e V3D com cada DTB oficial.
- Confirmar que a página 0, framebuffer, buffers VideoCore, CMA/reservas e janelas DMA não entram no allocator geral do XNU.
- Confirmar endereços bus-to-physical, máscaras DMA e limites de 30-bit do VideoCore; não assumir que endereço ARM e endereço de barramento sejam intercambiáveis.
- Fechar RTC/tempo inicial, reboot, power-off, watchdog e tratamento térmico/frequência.
- Gerar manifest de build com hashes de firmware, U-Boot, loader, XNU, patches, KC e rootfs.

### 2. XNU, CPU, SMP, timer, interrupções e MMIO

**Base integrada:** patch XNU ARM64 BCM2837, CPUIC, QA7 LocalIntc, ARMCTRL cascata e remoção do registro global dos controllers no `stop()`.

**Falta:**
- Auditar a cadeia inteira `FDT → IODeviceTreeSupport → nub → IOService matching → IOInterruptController → vector → handler`.
- Testar registro, enable, dispatch, disable, synchronize, unregister, rollback de `start()` parcial e restart de cada controller.
- Validar IRQ/FIQ local, ARMCTRL cascata, mailboxes/IPIs, afinidade, timer genérico, MPIDR e os quatro núcleos.
- Confirmar barreiras, cache clean/invalidate e ordem de publicação da spin table em cada CPU.
- Revisar todos os `reg`/ranges, tamanho e alinhamento MMIO, access width, endianess e atributos de memória.
- Confirmar que nenhum provider global fica registrado após falha de inicialização.
- Testes de stress SMP, IPI, timer, interrupções concorrentes e teardown em hardware.

### 3. SD, SDIO, armazenamento e raiz

**Base integrada:** caminho Arasan SDHCI/SD, IOStorageFamily, ext4 e driver de filesystem estão no caminho de imagem bootstrap.

**Fonte local, fora do produto:** `BCM2837SDHost` e `BCM2837SDIODevice` também dão suporte ao caminho SDIO usado pelo rádio; o host/driver exato selecionado precisa ser reconciliado para não criar dois providers concorrentes para o mesmo controlador.

**Falta:**
- Confirmar que somente um provider SD host é publicado para cada nó FDT.
- Validar identificação SD, negociação de clock, divisores, tensão, largura do barramento, reset, CMD/DAT, timeout, CRC e recuperação.
- Validar `IOBlockStorageDevice → IOStorageFamily → partição → ext4 → mount root`, leitura/escrita, flush, journal e reboot.
- Validar SDIO CMD52/CMD53, blocos, IRQ e power/reset para CYW43430/CYW43455.
- Testar cartões e operações longas nos três modelos.

### 4. USB host e dispositivos HID

**Fonte local, fora do produto:** `BCM2837DWC2`, enumeração USB, `BCM2837USBHostController : IOUSBControllerV2`, transporte SMSC, controladores e testes existem. O build atual não copia esses arquivos ao checkout PureDarwin nem cria um bundle BCM2837 para eles.

**Falta:**
- Integrar DWC2 como driver IOKit com personality FDT, MMIO, IRQ, DMA, dependências e bundle identificável.
- Integrar o UIM `IOUSBControllerV2` ao IOUSBFamily oficial; manter uma única autoridade de enumeração e ownership dos endereços.
- Fechar reset do core/PHY, FIFO, root port, velocidade, hub interno, TT/split transactions, endpoints, toggles, NAK/NYET/STALL, ZLP, timeouts e recuperação.
- Fechar canais DMA/transfer engine, async IN, concorrência RX/TX, cancelamento, timeout, hot-plug, unplug e teardown.
- Publicar devices/interfaces por nubs normais para que personalities oficiais de USB HID e composite possam fazer matching.
- Verificar inclusão de IOUSBFamily, IOUSBCompositeDriver, IOUSBHIDDriver e AppleUSBMergeNub no conjunto de KEXTs instalado/auxiliar, com versões e dependências coerentes.
- Testar hubs, teclado, mouse, armazenamento USB e dispositivos composite. QEMU generic usb-net não substitui teste LAN9514/LAN7800.

### 5. Ethernet cabeada

**Fonte local, fora do produto:** `SMSC9514Ethernet`, `SMSC9514USBTransport`, `LAN7800Ethernet` e `LAN7800USBDriver` existem, mas não estão no script de build da imagem.

**Falta:**
- LAN9514 (Pi 2 v1.2/Pi 3B): integrar o transporte e driver, MAC por mailbox/OTP conforme o board, reset, PHY, MDIO, autonegociação, duplex, RX/TX, filtros, estatísticas e recuperação.
- LAN7515/LAN7800 (Pi 3B+): integrar a função USB 0424:7800, seu transporte, OTP/EEPROM/MAC, PHY gigabit, flow control e estados de link.
- Corrigir arquitetura de matching para que o driver correto seja selecionado pelo VID/PID/interface, sem tentar iniciar LAN9514 em LAN7800 ou vice-versa.
- Integrar IONetworkingFamily, IONetworkStack, interface BSD, ifconfig, configd, DHCP, DNS e sshd.
- Testar tráfego bidirecional, MTU, checksum, multicast, carga prolongada, perda de link, recovery e boot sem cabo.

### 6. Wi-Fi

**Fonte local, fora do produto:** `BCM43430Wifi` e user client existem; o build atual não os integra.

**Falta:**
- Integrar o host SDIO correto e matching somente quando o FDT expuser o rádio.
- Validar identificação por chip/revisão, firmware, NVRAM, CLM/regulatory data, country code, MAC e sequência de power/reset.
- Validar SDPCM, flow control/credits, eventos, scan, associação WPA2, DHCP, roaming/reconnect e tráfego sustentado.
- Definir ABI kernel/userland estável e integração com o serviço de rede PureDarwin/Darwin 25. O fato de o driver expor `IOEthernetController` não comprova uma experiência Wi-Fi completa (segurança, configuração, associação e gestão de rádio).
- Pi 2 v1.2 deve ignorar ausência de rádio sem atrasar ou bloquear boot.

### 7. Bluetooth

**Fonte local, fora do produto:** `BCM43430Bluetooth` e user client existem; o caminho de build atual não os integra.

**Falta:**
- Integrar PL011/UART, BT_ON por mailbox/expander, RTS/CTS da Pi 3B+, H4, power-cycle e baud-rate negotiation.
- Selecionar patch/firmware por identificação real BCM43430A1 versus BCM4345C0.
- Integrar o host stack completo Darwin 25: HCI, L2CAP, SDP, RFCOMM, HID e BLE/GATT, com lifecycle e ABI coerentes.
- Integrar os serviços de userland para descoberta, pareamento, reconexão e dispositivos HID.
- Confirmar ausência de rádio no Pi 2 v1.2 sem bloqueio do boot.

### 8. DMA, GPIO, PWM e áudio

**Fonte local, fora do produto:** `BCM2837DMA`, `BCM2837PWM`, `BCM2837PWMAudio` e headers GPIO existem; não são copiados pelo script atual.

**Falta:**
- Integrar DMA como provider com ownership de canais, interrupções, cache coherency, alinhamento, endereços de barramento e cancelamento seguro.
- Integrar GPIO com atualização serializada de GPFSEL, mux, pull-up/down, edge/level IRQ e conflito de pinos.
- Integrar clock manager PWM com password, source/divider, busy/kill e timeout.
- Integrar IOAudioFamily e o driver PWM como dispositivo/engine com formatos, sample rates, buffers, mute/volume, underrun e stop.
- Resolver PWM0/PWM1/GPIO por placa via FDT/board compatible; não hardcode em função do SoC.
- Testar áudio físico, ambos os canais, frequência, ruído, DMA e teardown nos três modelos.

### 9. Framebuffer, VideoCore, VCHIQ, V3D e vídeo

**Fonte local, fora do produto:** `BCM2837V3D`, user client, validação e `BCM2837VCHIQ` existem; não são integrados à imagem.

**Falta:**
- Validar framebuffer GOP recebido no boot_args: endereço, tamanho, stride, formato, resolução, cacheability, reserva e mapeamento user/kernel.
- Integrar VCHIQ/mailbox, slots, doorbells, pagelists, memória compartilhada, cache, interrupções e user client.
- Integrar V3D com power manager, ASB, MMIO, IRQ, buffer objects, command validation, DMA, sincronização, timeouts e isolamento por processo.
- Provar que nenhuma alocação DMA ou user client pode escapar das regiões autorizadas.
- Implementar caminho de vídeo/decodificação só se os serviços de firmware e ABI estiverem fechados; VCHIQ compilado não comprova decodificação.
- Não declarar OpenGL acelerado sem um backend Darwin real ligado ao V3D. Mesa/DRM Linux não é substituto automático do caminho gráfico PureDarwin.

### 10. Darwin userland e serviços

**Base:** PureDarwin upstream fornece a maior parte do userland e frameworks para a release pinada; a imagem Pi atual é mínima e não foi validada como instalação completa.

**Falta:**
- Validar dyld, libSystem, objc4, Foundation, launchd PID 1, XPC, logging, console, permissões, mount, configd e system configuration na imagem final.
- Confirmar que kernel, KC, extensions, userland e frameworks vêm do mesmo conjunto Darwin 25.
- Integrar serviços de rede, storage, time, áudio e Bluetooth sem iniciar serviços que dependam de hardware ausente.
- Verificar memória sob pressão em 1 GB, caches, pageouts, jetsam/memorystatus e processos de longa duração.
- Incluir ferramentas administrativas, shell, certificados, timezone, DNS e recuperação de falhas.

### 11. AppKit e interface gráfica

**Base upstream disponível, mas fora da imagem Pi:** o commit PureDarwin pinado contém derivação ARM64 genérica `pdArm64.appkit`, `pdArm64.quartzcore`, `pdArm64.coregraphics`, `pdArm64.coretext`, `pdArm64.windowserver`, `pdArm64.neuswc` e `pdArm64.neuwld`. `appkitMsmArm64Build` é a variante específica da pilha MSM e não deve ser usada no BCM2837. Esta auditoria corrige a hipótese anterior de que só havia uma derivação AppKit ARM64 MSM: a derivação genérica já existe no package scope upstream.

**Backend de display identificado:** o recipe genérico `neuswc` usa `-Dvideo=fb -Dfb=darwin -Dinput=darwin` quando `libdrm=null`; o README do fonte confirma que Darwin usa `IOFramebuffer` e `IOHIDManager`. Portanto, o caminho planejado é WindowServer (cliente Wayland) → compositor `neuswc` (backend Darwin framebuffer) → `IOGOPFramebuffer`, com entrada via IOHID. Não é necessário inventar outro backend GOP antes de testar esse caminho existente.

**Estado do framework:** o handbook registra que CoreGraphics/Onyx2D usa CPU por padrão, com caminho GLES opcional, e que AppKit encaminha janelas ao WindowServer. Também lista `appkit-ff`, `cg-ff` e `frameworks-ff`; Firefox stock é registrado como executando sem modificações no upstream, mas isso não prova o desktop na Pi nem todos os símbolos/comportamentos de AppKit.

**Falta:**
- Expor os derivations genéricos `pdArm64.appkit`, `pdArm64.quartzcore`, `pdArm64.coregraphics`, `pdArm64.coretext`, `pdArm64.windowserver`, `pdArm64.neuswc` e `pdArm64.neuwld` ao conjunto de imagem BCM2837; não reutilizar `appkitMsmArm64Build`.
- Incluir a closure runtime real: CoreFoundation, Foundation, objc4/libSystem, Onyx2D, CoreGraphics, CoreText, QuartzCore, ApplicationServices, CoreServices/Carbon, WindowServer, Wayland, compositor, fonts e recursos.
- Integrar e configurar `neuswc` no modo Darwin framebuffer/input; confirmar que `IOGOPFramebuffer` publica um `IOFramebuffer` funcional com os formatos/stride aceitos e que IOHID entrega teclado/mouse.
- Integrar sessão, login, startup, focus, resize, clipboard, fonts e event loop; assegurar que o WindowServer alcança o compositor pelo socket Wayland.
- Rodar `appkit-ff`, `cg-ff` e `frameworks-ff` na imagem e corrigir incompatibilidades reais de ABI/símbolos.
- Só habilitar aceleração V3D/OpenGL depois de um backend Darwin real e testes físicos; o renderizador CPU do Onyx2D pode ser o primeiro caminho funcional.

### 12. Release, segurança e aceitação

**Falta:**
- Build limpo e reproduzível com manifest e checksums.
- Verificar KEXTs carregados, matching IOKit, dependências, bundle IDs, signatures/entitlements e ausência de bundles de outros SoCs na imagem.
- Testar boot, root mount, shell, rede, USB, HID, áudio, framebuffer e AppKit em cada modelo.
- Testar stress, reinicialização, desligamento, falhas de periféricos opcionais, remoção e recuperação.
- Publicar matriz de compatibilidade com resultados reais e artefatos de CI.
- Não fazer merge em `master` antes dos gates e sem autorização explícita.

## Manuais e fontes primárias que governam a implementação

1. Raspberry Pi: [Processors — BCM2837/BCM2837B0](https://www.raspberrypi.com/documentation/computers/processors.html) e [SBCs / componentes de placa](https://www.raspberrypi.com/documentation/computers/sbcs.html).
2. Broadcom/Raspberry Pi: [BCM2835 ARM Peripherals](https://www.raspberrypi.org/app/uploads/2012/02/BCM2835-ARM-Peripherals.pdf) — usar com a lista de erratas, não como fonte única.
3. Raspberry Pi: [BCM2836 ARM-local peripherals / Quad-A7 control](https://pip-assets.raspberrypi.com/categories/506-raspberry-pi-2-model-b/documents/RP-008250-DS-1-bcm2836-peripherals.pdf) e [Cortex-A53 MPCore TRM](https://developer.arm.com/documentation/ddi0500/latest/).
4. Microchip: [LAN9514 product page and DS00002306](https://www.microchip.com/en-us/product/LAN9514) e [LAN7800 datasheet DS00001992](https://ww1.microchip.com/downloads/en/DeviceDoc/LAN7800-Data-Sheet-DS00001992H.pdf).
5. PureDarwin: [Handbook](https://puredarwin.org/handbook/_Handbook.html), [Frameworks](https://puredarwin.org/handbook/frameworks.html), [Cocoa/AppKit](https://puredarwin.org/handbook/frameworks/cocoa.html), [Windows/Surfaces/Metal](https://puredarwin.org/handbook/frameworks/display.html), [Status](https://puredarwin.org/handbook/status.html).
6. U-Boot: [bootefi command](https://docs.u-boot.org/en/latest/usage/cmd/bootefi.html).
7. XNU e IOKit: usar as fontes e headers do commit PureDarwin pinado em `docs/repos-to-clone.md`; a assinatura real de cada API e o comportamento de `IOService`, `IOPlatformExpert`, `IOInterruptController`, `IOUSBControllerV2` e `IOAudioFamily` prevalecem sobre código de outra release.
8. USB, SD/SDIO, Bluetooth, ARM architecture e VideoCore: validar os protocolos nas especificações oficiais correspondentes e cruzar registros/errata com os drivers upstream de referência pinados; não tratar comentários de código ou exemplos Linux como especificação suficiente.

## Regra de conclusão

Um recurso só muda para concluído quando: (1) código integrado ao build, (2) bundle/personality/dependências presentes, (3) teste automatizado adequado aprovado, e (4) teste físico no hardware correspondente aprovado. O resultado da CI bootstrap atual não cumpre os quatro critérios para o sistema completo.
