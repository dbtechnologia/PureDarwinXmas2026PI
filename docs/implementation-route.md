# Rota de implementação — PureDarwin 2026 / BCM2837

> A ordem executável consolidada, incluindo gates de VM/QEMU, regressão e release, está em [implementation-execution-plan.md](implementation-execution-plan.md). Este documento mantém a rota técnica e as particularidades do hardware.

## Escopo imutável

## Evidência e foco do teste físico — Pi 3B+

O usuário confirmou que o hardware de teste é Raspberry Pi 3 Model B+ (BCM2837B0). Priorizar este alvo para o primeiro boot completo, sem inferir suporte físico nos demais modelos. A documentação oficial informa 1 GB RAM e identifica o hub/Ethernet integrado como LAN7515; a função Ethernet enumera como 0424:7800 (família LAN78xx). O DTB oficial usa bcm2710-rpi-3-b-plus.dtb e declara 1 GiB em /memory. Seus aliases são serial0=&uart1 (mini-UART) e serial1=&uart0 (PL011); o DTS habilita o PL011 para Bluetooth e a mini-UART está nos GPIO14/15.

Gate imediato: explicar a discrepância entre 1 GiB declarado no hardware/DTB e DRAM extent size observado nas capturas físicas (768 MiB na primeira e 896 MiB na mais recente), correlacionando /memory/reg, reserved-memory, EFI memory map, janela XNU, framebuffer e VideoCore carveouts. Capturar UART GPIO14/15 em 115200 8-N-1 e marcar os estágios pós-FDT antes de modificar o caminho de inicialização. Não suprimir MCFG nem introduzir ACPI/PCI como workaround.

No gate USB/Ethernet do 3B+, testar a topologia LAN7515 completa: hubs 0424:2514 e função Ethernet 0424:7800. A personalidade LAN7800 pode casar com a função Ethernet se o protocolo da família LAN78xx for compatível, mas não representa por si só o hub LAN7515 nem valida o dispositivo combinado.

Produto: PureDarwin 2026.12.1 / Darwin 25.5.0 / XNU 12377.121.6, somente Raspberry Pi 2 Model B, Pi 3 Model B e Pi 3 Model B+.

A trilha ARM64 atual cobre Pi 2 v1.2 (BCM2837A1), Pi 2 v1.3 (BCM2837B0), Pi 3B com BCM2837 ou BCM2837B0 e Pi 3B+ (BCM2837B0). Para Pi 2 v1.1 (BCM2836/Cortex-A7/ARMv7), é obrigatória uma segunda configuração de kernel/build ARMv7; não é correto declarar suporte dessa revisão usando a imagem ARM64. Nenhuma outra placa/SoC entra no produto. O FDT real de cada placa seleciona diferenças; não criar cópias desnecessárias de drivers comuns.

## Manuais e contratos consultados antes da implementação

- Documentação do produto e compatibilidade: `README.md`, `architecture.md`, `docs/device-support.md`, `docs/puredarwin-2026-bcm2837.md`, `docs/puredarwin-2026-migration.md`.
- Planejamento e serviços: `docs/roadmap.md`, `docs/backlog.md`, `docs/daemon-roadmap.md`, `docs/smp-bringup.md`, `docs/memory-pressure.md`, `docs/framebuffer-mapping.md`.
- Periféricos: `docs/ethernet-usb.md`, `docs/audio-bringup.md`, `docs/wifi-plan.md`, `docs/bluetooth-plan.md`, `docs/bluetooth-stack-plan.md`, `docs/gpu-opengl-plan.md`, `docs/v3d-bringup.md`, `docs/video-decode.md`.
- Proveniência e entradas externas: `docs/apple-oss-catalog.md`, `docs/repos-to-clone.md`.
- PureDarwin upstream: release/build handbook e framework compatibility; fonte fixada em `bc192982c6630fb340769a385f0df447b0c4cb60`.
- U-Boot v2026.10: contrato de `bootefi` e passagem explícita do FDT.
- Manuais de hardware: BCM2836 QA7 (20 páginas), BCM2835 ARM peripherals com errata, LAN9514 DS00002306A (54 páginas), LAN7800 DS00001992H (284 páginas), CYW43455, Product Brief Pi 3B+ e CM3+ para SD/SDIO. A auditoria lista URLs e a cobertura de cada um.
- Limitação documental: o databook completo do Synopsys DWC2 e documentação completa de VideoCore/VCHIQ não foram localizados em fonte pública; esses contratos permanecem abertos e exigem correlação com upstream/firmware e testes.
- XNU fixado: implementação de `IOInterruptController`, `IODeviceTreeSupport`, `IOPlatformExpert` e `PDArmCPU`; conferir comportamento real em código e headers, não extrapolar de exemplos de versões diferentes.

## Auditoria e matriz completa

A lista exaustiva de componentes, estado real do build, dependências, hardware e critérios de conclusão está em [auditoria integral](implementation-audit.md). O plano específico do host USB e das funções LAN9514/LAN7800 está em [plano USB](usb-support-plan.md). O backlog foi reorganizado por camadas e gates; os itens permanecem abertos até haver evidência.

## Regras de execução

1. Resolver primeiro contratos entre camadas: FDT, MMIO, IRQ, DMA/cache, provider IOKit, personalities, CMake target, bundle e consumidor.
2. Implementar por dependência; não ativar um consumidor antes de o provider estar integrado.
3. Um build integral por conjunto coerente de alterações. Corrigir falhas estáticas sem repetir builds que não as exercitam.
4. Preservar upstream pinado e aplicar patches locais de forma reversível; não deixar checkout upstream sujo.
5. Manter a imagem de produção limitada ao conjunto BCM2837 necessário. Código opcional só entra quando tiver target, personality, dependências e teste definidos.
6. Separar evidências: validação estática, compilação, imagem, bootloader/EFI, emulador e boot/periférico físico.
7. Não declarar suporte a placa ou periférico sem evidência específica; não declarar AppKit pronto apenas porque o source/stub existe.

## Fases e gates

### 0 — Fonte, documentação e contratos (auditoria inicial concluída; contratos de hardware continuam em revisão)
- Conferir versões, commits, origem dos componentes e os três modelos.
- Ler a documentação local e confrontar os contratos com os manuais primários: BCM2836 local peripherals, Cortex-A53 MPCore, BCM2835 peripherals (incluindo errata), datasheets LAN9514/LAN7800, documentação de placa Raspberry Pi e handbook PureDarwin.
- Mapear contratos do XNU/IOKit e diferenças por placa.
- Não confundir fontes presentes com fontes compiladas, KEXTs instalados, KEXTs na KC, dispositivos matched ou hardware validado.
- Saída: este roteiro e uma lista de pendências rastreável.

### 1 — Build reprodutível e boot chain (imagem ARM64 bootstrap aprovada em CI; hardware pendente; trilha Pi 2 v1.1/ARMv7 ainda não implementada)
- Fixar firmware, U-Boot e xnu-loader por commit.
- Empacotar os DTBs oficiais `bcm2710-rpi-2-b.dtb`, `bcm2710-rpi-3-b.dtb` e `bcm2710-rpi-3-b-plus.dtb`; confirmar seleção automática por `start.elf` e round-trip FAT.
- Adicionar alvo FDT/matching para Pi 2 v1.3 e validar Pi 3B BCM2837B0.
- Criar uma trilha ARMv7 independente para Pi 2 v1.1, incluindo kernel XNU, toolchain, loader, Nix e userland; manter a imagem ARM64 separada.
- Validar U-Boot EFI `bootefi`, FDT real, mapa EFI, reserva da página 0/spin table e janela RAM do XNU.
- Construir kernel/KC RELEASE, loader e imagem sem reutilizar artefatos antigos.
- Gate: CI estático + compilação + imagem + manifest/checksums. Depois, confirmar em cada placa.

### 2 — CPU, SMP, interrupções e MMIO (fase ativa)
- Validar MPIDR/FDT, quatro CPUs, spin table, PSCI, cache/barreiras e timer/FIQ.
- Fechar QA7 local-intc, mailbox/IPI, ARMCTRL cascata e ciclo completo de IRQ: registro, habilitação, dispatch, sincronização, desregistro e rollback.
- Validar nomes de controller derivados de phandle e remoção do registro global no stop.
- Conferir tradução bus-to-physical e limites dos mapas MMIO.
- Gate: build XNU/IOKit; teste de interrupção e SMP em Pi 2 v1.2, Pi 3B e Pi 3B+.

### 3 — SD, filesystem e raiz
- Provider `arm-io` → SDHCI → `IOBlockStorageDevice` → `IOStorageFamily` → partição → filesystem → montagem da raiz.
- Validar clocks/divisores, reset, timeouts, transferências PIO/DMA, interrupções reais e fallback de polling.
- Gate: leitura/escrita sustentada, reboot e montagem de raiz em cada placa.

### 4 — USB e Ethernet cabeada (KEXT separado preparado; CI e hardware pendentes)
- Confirmar o KEXT `BCM2837DWC2` com DWC2/UIM no build e na Kernel Collection, sem dependências de USB/rede no `PDArmPlatformExpert`.
- Confirmar LAN9514 (Pi 2 v1.2/Pi 3B) no caminho de transporte legado e LAN7800 (Pi 3B+) por matching VID/PID `0424:7800`.
- Fechar reset, FIFO, DMA, IRQ, root hub, enumeração, endpoints, hub traversal, cancelamento, recovery e teardown.
- Gate: CI de bundle/KC, depois enumeração, link, DHCP, tráfego bidirecional e transferência longa em hardware; boot não pode depender de cabo conectado.

### 5 — Rádio, áudio e GPIO opcionais
- Wi-Fi SDIO e Bluetooth UART apenas quando o FDT/hardware estiver presente; selecionar firmware por chip.
- PWM/DMA/áudio com roteamento por revisão: Pi 2 v1.2 PWM1/GPIO45; Pi 3B/3B+ PWM1/GPIO41.
- Gate: teste funcional por placa, ausência de rádio sem bloqueio de boot e teardown seguro.

### 6 — Framebuffer, VCHIQ e V3D
- Preservar regiões reservadas e metadados do framebuffer; validar stride, formato e atributos de cache.
- Integrar VCHIQ/mailbox/DMA e V3D somente depois de MMIO, IRQ e memória estarem corretos.
- Validar user clients, limites DMA, sincronização e segurança de command submission.
- Gate: teste físico em cada placa. Emulação ou renderização por software não prova aceleração de hardware.

### 7 — Userland Darwin 25 e AppKit
- Validar ABI Mach/syscall, dyld, libSystem, Objective-C runtime, Foundation e launchd na mesma imagem/kernel.
- Usar as derivações genéricas já existentes no package scope upstream: `pdArm64.appkit`, `pdArm64.quartzcore`, `pdArm64.coregraphics`, `pdArm64.coretext`, `pdArm64.windowserver`, `pdArm64.neuswc` e `pdArm64.neuwld`. Não usar `appkitMsmArm64Build` no BCM2837.
- Compor WindowServer (cliente Wayland) → `neuswc` (compositor Darwin framebuffer/input) → `IOGOPFramebuffer`/`IOFramebuffer` e `IOHIDManager`; confirmar o caminho com o FDT/GOP real antes de ativar a sessão.
- Instalar a closure CoreFoundation/Foundation/objc4/libSystem/Onyx2D/CoreGraphics/CoreText/QuartzCore/ApplicationServices/CoreServices/Carbon/fonts/Wayland/WindowServer/compositor.
- Onyx2D usa CPU por padrão; manter V3D/OpenGL como aceleração opcional posterior, não como pré-requisito para a primeira janela AppKit.
- Gate: `appkit-ff`, `cg-ff`, `frameworks-ff`, depois NSApplication/NSWindow/NSView, teclado/mouse e desenho real na saída GOP em cada placa; stubs ABI isolados não contam como framework funcional.

### 8 — Compatibilidade ARMv7 para Pi 2 v1.1
- Criar perfil XNU ARMv7/Cortex-A7 e toolchain/boot chain de 32 bits sem contaminar o build ARM64.
- Portar somente os providers e frameworks compatíveis com a revisão; não presumir que a pilha ARM64 de CPUIC/EFI serve sem adaptação.
- Gate: boot, SMP, SD/root e periféricos essenciais físicos em Pi 2 v1.1.

### 9 — Aceitação e release
- Build limpo, manifest, checksums e artefatos rastreáveis.
- Boot completo independente em Pi 2 v1.1/1.2/1.3, Pi 3B (BCM2837 e BCM2837B0) e Pi 3B+.
- Testar SD, USB, Ethernet, Wi-Fi/Bluetooth presentes, áudio, framebuffer e GPU conforme cada placa.
- Só então fechar suporte e preparar release. Não fazer merge em `master` sem autorização.

## Estado atual da implementação

O estado por camada, inclusive o que existe apenas como fonte e o que entra na imagem, está discriminado em [auditoria integral](implementation-audit.md). A imagem atual continua sendo bootstrap; não marcar fases de USB, rede, rádio, áudio, V3D, AppKit ou aceitação física como concluídas.

## Evidências atuais

- Os runs push `51989113215` e `51990047178` passaram em static-contracts e no job de build da imagem bootstrap.
- Isso prova que o caminho atual compila e gera a imagem experimental na CI; não prova boot físico, montagem de raiz nem periféricos.
- A branch de trabalho permanece `gpt/puredarwin-2026-migration`; `master` permanece preservada.
- A correção mais recente desta rota adiciona deregistro explícito dos controladores QA7/ARMCTRL no `stop()`, evitando manter no registro global do IOPlatformExpert um controller que já liberou seu MMIO.
