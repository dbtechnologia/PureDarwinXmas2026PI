# Auditoria integral de implementação — PureDarwin 2026 BCM2837

## Resultado executivo

**Atualização de 28-12-2026:** a imagem inicializa até o shell root em QEMU `raspi3b`. A causa da parada após `MCFG` foi encontrada no kernel, não no loader; os 14 defeitos corrigidos estão em [evidência de boot em QEMU](qemu-boot-evidence.md). O restante desta auditoria descreve o estado anterior onde contradisser aquele documento. Validação física continua pendente em todas as placas.

## Evidência de bring-up físico — Raspberry Pi 3 Model B+ (BCM2837B0)

A placa usada no teste físico foi identificada pelo usuário como Raspberry Pi 3B+. Esta é a referência física primária para a próxima rodada; não generalizar o resultado como validação de Pi 2 ou Pi 3B.

### Contratos específicos confirmados nas referências primárias
- SoC BCM2837B0, Cortex-A53 ARMv8 de 64 bits, quatro núcleos e 1 GB LPDDR2.
- O 3B+ usa o dispositivo combinado LAN7515 (hub USB 2.0 + função Ethernet Gigabit). A função Ethernet enumera como Microchip VID:PID 0424:7800 e usa o protocolo/controlador da família LAN78xx. Portanto, o driver Ethernet LAN7800 existente pode atender a função Ethernet se o protocolo/IDs forem compatíveis, mas a topologia física é LAN7515 + hub; o suporte do hub e o encadeamento de portas USB também precisam ser tratados. Não confundir o LAN7515 físico com um LAN7800 standalone nem assumir USB SuperSpeed no Pi: o host BCM2837 é USB 2.0.
- O DTB oficial bcm2710-rpi-3-b-plus.dtb identifica raspberrypi,3-model-b-plus, inclui a topologia bcm283x-rpi-lan7515 e declara memory@0 com 1 GiB.
- No DTB Pi 3B+, os aliases são `serial0 = &uart1` e `serial1 = &uart0`. O DTS de Bluetooth habilita `uart0` (PL011) para o rádio e deixa `uart1` (mini-UART) desabilitado para Bluetooth; `serial0` é portanto o alias da mini-UART nos GPIO14/15. Não confundir `serial1` com a mini-UART. O loader BCM2837 pinado usa diretamente AUX mini-UART em `0x3f215040`, 115200 8-N-1, com `enable_uart=1` e `core_freq=250` na imagem. Não foi encontrado `stdout-path = serial1` como propriedade padrão no DTS consultado.

### Discrepância observada na captura física
A linha DRAM extent base=0x0 size=0x30000000 reporta 768 MiB, enquanto a especificação do 3B+ e o DTB oficial declaram 1 GiB. Não assumir automaticamente que 256 MiB estão disponíveis para XNU nem que o valor é erro: comparar /memory/reg, todos os nós reserved-memory, o mapa EFI/loader, a janela contígua escolhida por FindXnuWindow, framebuffer/VideoCore e reservas de firmware. O valor gerenciado por XNU deve ser explicado por uma partição contígua válida e reservas explícitas; não pode resultar de truncamento silencioso de RAM. A primeira captura física mostrava 0x30000000 (768 MiB); a captura associada ao build #784 mostra 0x38000000 (896 MiB). A diferença entre as capturas não prova que o mapa EFI foi corrigido: comparar os logs EFI por descritor e os hashes exatos das imagens.

### Plano específico de diagnóstico/aceitação 3B+
1. Fixar DTB, firmware, U-Boot, xnu-loader, configuração e imagem por hash para que a captura seja reproduzível.
2. Capturar UART TX/RX em 115200 8-N-1 desde o firmware até o último estágio XNU; comparar com HDMI. No 3B+, usar GPIO14/15 e a mini-UART AUX (`serial0` no alias DTS; MMIO `0x3f215040`), sem conflitar com o PL011 (`serial1`) usado pelo Bluetooth.
3. Registrar FDT /model, /compatible, /memory/reg, /reserved-memory, /chosen/stdout-path se presente, aliases serial0/serial1, /soc/usb, /soc/mmc, interrupt controllers e clocks.
4. Instrumentar marcadores de entrada/saída depois do FDT flatten, antes/depois de PE_init_platform, CPU/SMP, timer/IRQ, IOKit DeviceTreeSupport e matching do root/platform expert. O marcador deve usar o console já inicializado; evitar MMIO ad hoc e não alterar os mapas validados.
5. Reconciliar 1 GiB de RAM física com mapa EFI e memória entregue ao allocator; validar limites, alinhamento, page zero/spin table, framebuffer e VideoCore carveouts.
6. Depois de resolver o ponto de parada, validar DWC2 root hub, hubs internos LAN7515 (VID:PID 0424:2514), Ethernet LAN78xx (0424:7800), HID, link, DHCP e tráfego. O Pi 3B+ não passa no gate Ethernet se apenas a função 0424:7800 for reconhecida mas os hubs/portas da topologia não forem enumerados.
7. Não alterar loader, MMIO, FDT ou MCFG com base apenas na última linha HDMI. Ausência de MCFG não é por si uma falha nesta plataforma FDT.

## Evidência de boot físico recebida — 2026-12-27

Uma captura HDMI de uma inicialização ARM64 BCM2837 foi recebida. A última saída visível é:

```text
DT: imported 124 fdt nodes
DT: flattening into 1048576-byte buffer
DT: built 52084 bytes
MCFG: not found in ACPI
```

A captura também mostra: kernel Mach-O e segmentos carregados, boot-info guard liberado, EFI system/config tables copiadas, volume ext4 localizado no disco de boot, FDT importado, quatro modelos de CPU publicados, timer genérico identificado e região ARM I/O publicada.

**Interpretação limitada pela evidência:** o kernel passou pelo loader, mapeamento inicial de imagem e importação/flattening do FDT. A mensagem MCFG informa ausência de uma tabela ACPI de configuração PCIe; por si só, não é diagnóstico de falha no Raspberry Pi, cujo hardware é descrito pelo FDT. A captura não contém panic, backtrace ou mensagem de timeout que identifique a causa da parada. O último texto exibido não prova que a execução travou exatamente dentro da rotina MCFG.

**Próxima investigação obrigatória antes de alterar o caminho de boot:**
- Capturar a saída UART completa desde o início, com a mesma imagem e DTB, até depois da última linha HDMI.
- Registrar modelo/revisão exatos da placa, versão de firmware, DTB selecionado e boot arguments efetivos.
- Verificar se há novas linhas na UART após a última linha HDMI; isso separa travamento real de console framebuffer sem atualização.
- Instrumentar pontos de entrada/saída após o flattening FDT e no início/fim da inicialização de plataforma, CPU, interrupções e bus matching, sem alterar os endereços/reservas já validados.
- Só corrigir o subsistema indicado pelo log/backtrace; não suprimir a mensagem MCFG nem introduzir ACPI/PCI genérico como workaround para uma plataforma FDT.


O repositório já contém um caminho experimental de boot e um conjunto grande de fontes de drivers. Isso não equivale a um sistema completo: a imagem produzida pelo script atual continua sendo uma **imagem bootstrap mínima**. O `PDArmPlatformExpert` permanece limitado ao bus BCM2837, QA7 LocalIntc, ARMCTRL, mailbox e SDHCI/SD. A revisão atual prepara um KEXT separado `BCM2837DWC2` para DWC2/UIM, LAN9514 e LAN7800, com CMake, Info.plist, dependências e inclusão explícita na composição Nix e na Kernel Collection. O build #784 aprovou a compilação da imagem bootstrap com essa composição; ainda faltam inspeção funcional do artefato, matching IOKit, enumeração, tráfego e testes físicos. A ponte ativa usa `BCM2837USBController : IOUSBController` síncrono, conforme o contrato da versão PureDarwin pinada; o header `BCM2837USBHostController : IOUSBControllerV2` é histórico e não deve ser descrito como a implementação ativa. Nenhum desses passos comprova funcionamento físico.

A ordem correta é integrar os providers de hardware primeiro, depois seus consumidores, frameworks e serviços. Ativar todos os fontes de uma vez sem resolver CMake, personalities, dependências de bundle, ABI, DMA e teardown pode produzir um Kernel Collection que compila, mas falha ao iniciar ou deixa dispositivos sem provider.

## Escopo de produto e matriz de revisões

O pedido de suporte a “Raspberry Pi 2” precisa ser interpretado por revisão de placa, não como um único alvo de CPU. A documentação oficial da Raspberry Pi confirma três gerações de SoC no Model B: BCM2836/Cortex-A7 ARMv7 na revisão 1.1, BCM2837A1/Cortex-A53 ARM64 na revisão 1.2 e BCM2837B0/Cortex-A53 ARM64 na revisão 1.3. O Pi 3B também existe em lotes BCM2837 e BCM2837B0; o Pi 3B+ usa BCM2837B0.

| Modelo/revisão | SoC/CPU | USB/Ethernet cabeada | Rádio onboard | Estado deste branch |
|---|---|---|---|---|
| Pi 2 Model B v1.1 | BCM2836 / Cortex-A7 / ARMv7 | DWC2 + LAN9514 | Não | Fora do kernel ARM64 atual; requer kernel/build ARMv7 dedicado |
| Pi 2 Model B v1.2 | BCM2837A1 / Cortex-A53 / ARM64 | DWC2 + LAN9514 | Não | Alvo ARM64 declarado; hardware não validado |
| Pi 2 Model B v1.3 | BCM2837B0 / Cortex-A53 / ARM64 | DWC2 + LAN9514 | Não | Usa o DTB bcm2710-rpi-2-b; clock/thermal e hardware ainda precisam de teste |
| Pi 3 Model B (lotes iniciais) | BCM2837 / Cortex-A53 / ARM64 | DWC2 + LAN9514 | CYW43438 / BCM43430A1 | Alvo ARM64; hardware não validado |
| Pi 3 Model B (lotes posteriores) | BCM2837B0 / Cortex-A53 / ARM64 | DWC2 + LAN9514 | CYW43438 / BCM43430A1 | Validar FDT, clock e matching por revisão |
| Pi 3 Model B+ | BCM2837B0 / Cortex-A53 / ARM64 | DWC2 + LAN7515/LAN7800 | CYW43455 / BCM4345C0 | Alvo ARM64; hardware não validado |

Para entregar “Pi 2” ARM64, o produto cobre v1.2 (BCM2837A1) e v1.3 (BCM2837B0). Ambas as revisões usam o DTB bcm2710-rpi-2-b, cuja compatibilidade de placa inclui raspberrypi,2-model-b-rev2. A v1.1 (BCM2836/ARMv7) continua exigindo uma trilha ARMv7 separada. Não se deve tentar inicializar BCM2836 com o kernel ARM64 atual. O caminho ARM64 permanece compartilhado entre BCM2837 e BCM2837B0; o FDT e os identificadores de placa/revisão escolhem as diferenças. Não inferir rádio, clock, GPIO ou LAN somente pelo nome do SoC.

## Estado por camada

O plano executável e a estratégia de validação iterativa estão em [implementation-execution-plan.md](implementation-execution-plan.md). A CI atual executa contratos estáticos e build da imagem bootstrap; não executa boot QEMU do artefato atual. Os harnesses QEMU existentes não devem ser conectados até confirmar compatibilidade de kernel, imagem, firmware, máquina e comandos.

Legenda:
- **Base integrada:** fonte é incorporado ao build atual, mas ainda exige validação funcional/hardware.
- **Fonte local, fora do produto:** há código no repositório, mas o script de produção não o integra.
- **Dependência ausente/aberta:** falta fechar API, bundle, serviço, firmware ou backend.
- **Não validado:** não há evidência de teste físico nesta branch.

### 1. Firmware, boot EFI, memória e identidade da placa

**Base integrada:** firmware Raspberry Pi, U-Boot ARM64, xnu-loader EFI e FDT real são pinados. O script verifica revisões, patches, a reserva da página zero/spin table e a janela de RAM EFI. A auditoria encontrou que a imagem anterior não empacotava os DTBs que `start.elf` seleciona por modelo. O script agora inclui e valida os três DTBs oficiais (Pi 2B, Pi 3B e Pi 3B+) e faz leitura de volta da partição FAT; o novo build CI ainda precisa confirmar essa alteração.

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

### Nota de compatibilidade IOUSBFamily

O build PureDarwin fixado em bc192982c6630fb340769a385f0df447b0c4cb60 contém uma reconstrução síncrona de IOUSBController. A classe base não aciona UIMInitialize/UIMFinalize e não implementa a cadeia de inicialização/root hub de um controlador Apple V2. O adaptador novo utiliza a superfície real: UIMOpenPipe/UIMClosePipe/UIMAbortPipe/UIMClearPipeStall/UIMDeviceRequest/UIMReadWrite. O método base CreateAndConfigureDevice() é a publicação de devices adotada. A implementação atual cobre control, bulk e interrupt via o transfer engine DWC2; não reivindica isochronous nem semântica UIM assíncrona. A fila assíncrona e o uso de canais parked-IN continuam como trabalho de integração separado. A opção antiga usb-apple-hub é ignorada enquanto AppleUSBHub não for incluído no produto, mantendo DWC2 como único enumerador.

### 4. USB host e dispositivos HID

**Integração compilada no CI; hardware ainda não validado:** o patch de build cria `BCM2837DWC2.kext` separado e integra `BCM2837USBController : IOUSBController`, contra a API síncrona realmente implementada pelo PureDarwin pinado. A execução PR #735 (commit `79d1c860797cfaa378de1061a4f40b6b39b17941`) concluiu com sucesso o build da imagem bootstrap e publicou o artefato `puredarwin-2026-rpi-bcm2837-image` (1.208.174.135 bytes). Os fontes antigos `BCM2837USBHostController : IOUSBControllerV2` são preservados no repositório, mas não são copiados nem compilados pelo bundle. A personality FDT/USB e as dependências IOUSBFamily/IONetworkingFamily/PDArmPlatformExpert permanecem no KEXT dedicado; o `PDArmPlatformExpert` não recebe dependências de USB/rede. Esse resultado comprova o build da composição, não o boot, matching, transferências nem funcionamento físico do USB.

**Falta:**
- Confirmar compilação do KEXT dedicado, matching FDT do nó `usb`, inicialização DWC2 e carregamento da ponte síncrona `BCM2837USBController : IOUSBController` no artefato.
- Confirmar no build e em hardware que o enumerador privado DWC2 é a única autoridade de enumeração/atribuição de endereços e que o UIM apenas publica os dispositivos elegíveis ao IOUSBFamily. LAN9514 permanece no transporte legado e deve continuar excluído da publicação UIM; LAN7800 deve fazer matching como `IOUSBDevice` sem segunda enumeração.
- Fechar reset do core/PHY, FIFO, root port, velocidade, hub interno, TT/split transactions, endpoints, toggles, NAK/NYET/STALL, ZLP, timeouts e recuperação.
- Fechar canais DMA/transfer engine, async IN, concorrência RX/TX, cancelamento, timeout, hot-plug, unplug e teardown.
- Publicar devices/interfaces por nubs normais para que personalities oficiais de USB HID e composite possam fazer matching.
- Confirmar no artefato que IOUSBFamily, IOUSBCompositeDriver, IOUSBHIDDriver, AppleUSBMergeNub, IONetworkingFamily, IOHIDFamily e `BCM2837DWC2.kext` estão instalados e na Kernel Collection, com versões/dependências coerentes.
- Testar hubs, teclado, mouse, armazenamento USB e dispositivos composite. QEMU generic usb-net não substitui teste LAN9514/LAN7800.

### 5. Ethernet cabeada

**Integração preparada, CI pendente:** LAN9514 é mantido no caminho de transporte legado do DWC2 para Pi 2 v1.2/v1.3 e Pi 3B; LAN7800 é adicionado ao KEXT separado com matching USB `0424:7800` para Pi 3B+. Ainda não há prova de link, tráfego ou recuperação em hardware.

**Falta:**
- LAN9514 (Pi 2 v1.2/Pi 3B): integrar o transporte e driver, MAC por mailbox/OTP conforme o board, reset, PHY, MDIO, autonegociação, duplex, RX/TX, filtros, estatísticas e recuperação.
- LAN7515 (Pi 3B+): é o combo hub USB 2.0 + controlador Ethernet da família LAN78xx; a função Ethernet é exposta como USB VID:PID 0424:7800, e o driver LAN78xx/LAN7800 é a base de protocolo apropriada. Integrar matching para esse VID:PID, transporte, OTP/EEPROM/MAC, PHY gigabit, flow control e estados de link. O barramento da placa continua USB 2.0 High-Speed, não SuperSpeed.
- Corrigir arquitetura de matching para que o driver correto seja selecionado pelo VID/PID/interface: LAN9514 usa 0424:9514 e LAN7515 apresenta Ethernet 0424:7800, sem tentar iniciar um driver no dispositivo errado.
- Confirmar no KEXT dedicado o CMake target, Info.plist/personality, bundle ID, dependências, matching por VID/PID e instalação dos drivers LAN9514/LAN7800; a criação dos metadados pelo patch ainda aguarda compilação e verificação no artefato.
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

**Atualização de 28-12-2026:** o desktop Argon entrou na imagem e funciona em QEMU; veja [framebuffer](framebuffer-mapping.md). O texto abaixo registra a auditoria anterior.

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

Os PDFs abaixo foram abertos e as seções pertinentes identificadas; a matriz de auditoria registra o que cada documento realmente cobre. Isso não significa que todo o texto de cada manual de silício proprietário esteja publicamente disponível.

1. **Identificação de revisões/SoCs:** Raspberry Pi [Processors](https://www.raspberrypi.com/documentation/computers/processors.html), [SBCs](https://www.raspberrypi.com/documentation/computers/sbcs.html) e [Product Change Note 20 — Pi 2 Model B BCM2836/BCM2837A1](https://pip-assets.raspberrypi.com/categories/889-pcn/documents/RP-004577-PC-1-Raspberry%20Pi%202%20Model%20B%2C%20Use%20of%20BCM2836%20and%20BCM2837A1%20SoC%20variants.pdf).
2. **Periféricos comuns:** [BCM2835 ARM Peripherals (PDF)](https://www.raspberrypi.org/app/uploads/2012/02/BCM2835-ARM-Peripherals.pdf) descreve timers, interrupt controller, GPIO, USB, PCM/I2S, DMA, I2C, SPI, PWM e UART. A própria Raspberry Pi alerta que há erros conhecidos e errata; cada registro usado deve ser conferido contra errata e código de referência.
3. **Local CPU/IRQ/SMP do BCM2836/BCM2837:** [BCM2836 QA7 ARM-local peripherals, Rev 3.4 (PDF, 20 páginas)](https://pip-assets.raspberrypi.com/categories/506-raspberry-pi-2-model-b/documents/RP-008250-DS-1-bcm2836-peripherals.pdf) cobre timer 64-bit, roteamento de IRQ/FIQ, mailboxes e registradores QA7. Não substitui o manual de periféricos comuns. Complementar com [Cortex-A53 MPCore TRM](https://developer.arm.com/documentation/ddi0500/latest/) e ARM Architecture Reference Manual.
4. **USB/Ethernet LAN9514:** [Microchip DS00002306A (PDF, 54 páginas)](https://ww1.microchip.com/downloads/en/DeviceDoc/00002306A.pdf): hub USB 2.0 de quatro portas, TT por porta, power/over-current, MAC/PHY 10/100, endpoints Control/Interrupt/Bulk IN/OUT e EEPROM.
5. **USB/Ethernet LAN7800:** [Microchip DS00001992H (PDF, 284 páginas)](https://ww1.microchip.com/downloads/en/DeviceDoc/LAN7800-Data-Sheet-DS00001992H.pdf): USB device controller, FIFOs RX/TX, MAC, GPHY, EEPROM/OTP, reset, clocks e power management. A Pi 3B+ conecta esse dispositivo por USB 2.0; não se deve inferir throughput SuperSpeed do chip.
6. **Wi-Fi/Bluetooth:** [Infineon CYW43455 datasheet (PDF)](https://www.infineon.com/assets/row/public/documents/non-assigned/49/infineon-cyw43455-datasheet-en.pdf); complementar com firmware/NVRAM/CLM e documentação específica do CYW43438. O datasheet do chip não substitui os dados de placa/regulatory.
7. **Display e produto:** [Raspberry Pi 3B+ Product Brief](https://pip-assets.raspberrypi.com/categories/532-raspberry-pi-3-model-b/documents/RP-008338-DS-2-raspberry-pi-3-b-plus-product-brief.pdf) e [Compute Module 3+ datasheet](https://www.raspberrypi.org/documentation/hardware/computemodule/datasheets/rpi_DATA_CM3plus_1p0.pdf) para conexões SD/SDIO, USB e interfaces da família BCM283x.
8. **PureDarwin:** [Handbook](https://puredarwin.org/handbook/_Handbook.html), [Frameworks](https://puredarwin.org/handbook/frameworks.html), [Cocoa/AppKit](https://puredarwin.org/handbook/frameworks/cocoa.html), [Display](https://puredarwin.org/handbook/frameworks/display.html) e [Status](https://puredarwin.org/handbook/status.html), além das fontes/headers pinados no commit PureDarwin registrado em `docs/repos-to-clone.md`.
9. **U-Boot/XNU/IOKit:** [U-Boot bootefi](https://docs.u-boot.org/en/latest/usage/cmd/bootefi.html); fontes do XNU 12377 e IOKit no commit pinado. Os headers e implementações reais de `IOService`, `IOPlatformExpert`, `IOInterruptController`, `IOUSBController` e `IOAudioFamily` prevalecem sobre APIs de outras releases. Em USB, o contrato válido para este build é a reconstrução síncrona local de `IOUSBController`; o header histórico `IOUSBControllerV2` não deve ser tratado como UIM compatível sem implementação real correspondente.
10. **Lacunas documentais explícitas:** o manual interno Synopsys DWC2 e documentação completa de VideoCore/VCHIQ não estão disponíveis na documentação pública examinada. Para esses blocos, a implementação deve ser correlacionada com o código upstream de referência, device tree/firmware oficial, errata e testes de hardware; Linux não é especificação de API IOKit. Não declarar o contrato fechado enquanto essa correlação estiver incompleta.

## Regra de conclusão

Um recurso só muda para concluído quando: (1) código integrado ao build, (2) bundle/personality/dependências presentes, (3) teste automatizado adequado aprovado, e (4) teste físico no hardware correspondente aprovado. O resultado da CI bootstrap atual não cumpre os quatro critérios para o sistema completo.


## Diagnóstico físico Pi 3B+ — MCFG, memória e handoff EFI (27-12-2026)

### Evidência da captura

A captura física termina após `MCFG: not found in ACPI`. A mensagem foi localizada no código upstream pinado de `PureDarwin/xnu-loader/src/boot.c`, dentro de `boot_build_args()`. A busca por MCFG preenche apenas os campos PCI legacy (`pciConfigSpaceBaseAddress`, `pciConfigSpaceStartBusNumber`, `pciConfigSpaceEndBusNumber`) quando a tabela existe. A ausência de MCFG não é fatal nesse caminho e o código prossegue para a construção dos argumentos ARM64, reserva do mapa de memória, `ExitBootServices` e salto para XNU. Raspberry Pi 3B+ não deve receber uma tabela MCFG fictícia: seus periféricos integrados são descritos pelo FDT e não dependem de PCI ECAM.

A mensagem final na fotografia não identifica a instrução que parou. Não atribuir o travamento a MCFG, PDACPIPlatform ou ao kernel sem um marcador posterior. O próximo artefato de diagnóstico inclui marcadores seriais nos limites de `boot_fill_video`, sondagem GOP ARM64, construção dos boot args ARM64, reserva do mapa EFI, retorno de `ExitBootServices` e imediatamente antes do salto (com endereços de boot_args, entry e stack). A última mensagem visível permitirá separar falha no loader, GOP/EFI, saída dos serviços EFI ou handoff para XNU.

### Correlação entre memória EFI, DRAM extent e GPU

A fotografia contém **dois valores distintos**, que não podem ser tratados como o mesmo tamanho de RAM:

- `xnu window: 0x1000 - 0x38000000`: o fim da maior janela contígua encontrada pelo `FindXnuWindow()` no mapa UEFI. O limite superior é 896 MiB.
- `DT: DRAM extent base=0x0 size=0x30000000`: a propriedade `dram-size` calculada por `app_detect_physical_memory_extent()`; equivale a 768 MiB.

O segundo valor **não** é `0x38000000`. Também não há evidência na captura do `config.txt` ou do valor `gpu_mem`; portanto, não atribuir a diferença a uma reserva de 128 MiB do VideoCore. O DTB oficial do Pi 3B+ declara 1 GiB em `/memory/reg`. É necessário comparar, na mesma inicialização, esse nó, `reserved-memory`, o mapa EFI completo, o carveout VideoCore/framebuffer e os intervalos usados por `FindXnuWindow()` e `app_detect_physical_memory_extent()`. Os dois algoritmos selecionam conjuntos de descritores diferentes e não são intercambiáveis.

Não alterar `physBase`, `memSize`, `dram-base/size`, reservas do firmware ou `gpu_mem` até explicar a diferença com o FDT, o mapa EFI e os parâmetros reais da imagem.
**Instrumentação adicionada ao próximo build:** o loader BCM2837 enumera cada descritor EFI no momento em que app_detect_memory() é consultado, identificando a passagem (pass=0 para o total físico e pass=1 para o extent), índice, tipo, endereço inicial, número de páginas e atributos. build_arm64_boot_args() também imprime o total aceito, physBase, memSize calculado e a janela [g_xnu_window_lo, g_xnu_window_hi). A extração do total para uma variável local preserva a mesma expressão usada anteriormente; a instrumentação não altera os critérios de aceitação nem os tamanhos calculados. O objetivo é identificar descritores que mudem de tipo/atributos entre as leituras; não é um workaround de memória.

### Correlação ACPI versus FDT

A plataforma BCM2837 deve selecionar seu PlatformExpert ARM/FDT e seus controladores QA7/ARMCTRL/GIC conforme a revisão do SoC. O log `MCFG: not found in ACPI` é gerado no loader antes do handoff e não demonstra que o `PDACPIPlatformExpert` tenha sido carregado. A exclusão do bundle ACPI x86 da imagem só deve ocorrer se a closure/Kernel Collection confirmar sua inclusão indevida; não mascarar a mensagem do loader nem adicionar dependência ACPI ao Raspberry.

### Correlação do perfil EFI selecionado pelo Nix

A derivação da imagem `imageArm64Bcm2837Build` usava `xnuLoaderArm64`, cujo binding upstream é `xnu-loader.packages.${system}.arm64-virt` (perfil `qemuvirt`). O flake pinado do xnu-loader também oferece o target `arm64`, que define `platform = "bcm2837"` e compila com `XNU_LOADER_PLATFORM_BCM2837`. Portanto, o artefato EFI não estava correlacionado com a plataforma BCM2837 para a qual kernel, FDT e KEXTs eram preparados.

O patch Nix foi corrigido para declarar `xnuLoaderArm64Bcm2837` a partir do output `arm64` e usá-lo somente na imagem Pi. O output `arm64-virt` permanece disponível para QEMU e outras imagens virtuais. A linha da captura que relata uma janela `arm-io` genérica e `gic0` é compatível com a seleção do perfil genérico/virtual, mas somente a recompilação e um novo boot físico confirmarão a correção. O CI agora verifica tanto a definição quanto o uso desse binding.


### Critério para o próximo teste físico

Gravar a imagem produzida a partir do commit com marcadores e capturar a UART a 115200 8-N-1 desde o início. Registrar a última linha `BCM2837 stage:` e os três valores `BCM2837 handoff`. Se houver `ExitBootServices complete` e os três valores de handoff, mas não houver log de XNU, investigar endereço de entry, stack, EL, MMU/cache e contrato de boot ARM64. Se o marcador de GOP não aparecer, investigar GOP/protocolos de vídeo. Se o último marcador for anterior a `ExitBootServices`, investigar a invalidação do EFI memory map e o retry com a map key atualizada.

Nenhuma conclusão de boot completo é permitida sem o teste físico após essa instrumentação. Nenhum arquivo funcional foi removido como parte deste diagnóstico.
