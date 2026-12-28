# Plano USB — DWC2, IOUSBFamily e Ethernet Raspberry Pi

## Arquitetura correta

O BCM2837 usa o host Synopsys DesignWare USB 2.0 OTG (DWC2). O driver local `BCM2837DWC2` é o mecanismo de baixo nível: MMIO, reset, FIFO, canais, DMA, IRQ, transferências e enumeração. Ele não herda de `IOUSBController`.

A ponte para o IOKit USB é BCM2837USBController : IOUSBController. A escolha decorre do contrato efetivamente pinado neste repositório: o header e a implementação IOUSBController do PureDarwin expõem UIMOpenPipe, UIMClosePipe, UIMAbortPipe, UIMClearPipeStall, UIMDeviceRequest e UIMReadWrite síncronos. O header histórico IOUSBControllerV2 existe no source tree, mas não é a ABI usada pelo controller reconstruído: IOUSBControllerV2::CreateDevice() retorna kIOReturnUnsupported e o start() base não chama os métodos UIMCreate*. Usar o V2 anterior nessa revisão seria sair do contrato upstream real. A nova ponte cria devices com IOUSBController::CreateAndConfigureDevice(), mantém estado de endpoint e transfere os dados pelo engine DWC2 existente.

O código ainda tem caminhos especiais de Ethernet: `SMSC9514Ethernet` é iniciado pelo DWC2 através de `SMSC9514USBTransport`; LAN7800 tem `LAN7800USBDriver` separado. Esses caminhos não devem ser considerados um único driver genérico nem suporte completo de Ethernet.

## Hardware

- Pi 2 v1.2 e Pi 3B: Microchip SMSC LAN9514 (USB 0424:ec00), hub USB 2.0 de quatro portas e MAC/PHY 10/100.
- Pi 3B+: LAN7515 com função LAN7800 (USB 0424:7800), hub USB e MAC/PHY gigabit que negocia até 1 Gbit/s internamente; o caminho USB 2.0 do BCM2837 limita a taxa real.
- Todos: DWC2 é o host controller e ponto único de dependência para dispositivos USB onboard e externos.

## Estado real na branch

- Os fontes DWC2, enumeração, a ponte síncrona BCM2837USBController : IOUSBController, a ponte histórica BCM2837USBHostController : IOUSBControllerV2 (preservada, fora do build atual), transporte SMSC, LAN9514, LAN7800 e testes estão no repositório.
- O novo patch `puredarwin-bcm2837-xnu-usb.patch` cria um KEXT próprio, `BCM2837DWC2.kext`, sob `USB/BCM2837DWC2`; ele não adiciona dependências de USB/rede ao `PDArmPlatformExpert`.
- A opção CMake `PD_ENABLE_BCM2837` é ativada somente pela composição Nix da imagem Pi. O novo KEXT declara dependências explícitas de IOUSBFamily, IONetworkingFamily e PDArmPlatformExpert (provedor do mailbox), além dos diretórios de headers necessários.
- O KEXT separado é incluído tanto no conjunto instalado quanto na Kernel Collection BCM2837, junto de IOUSBFamily, IONetworkingFamily, IOHIDFamily e drivers USB de classe selecionados.
- A personality FDT do DWC2 usa o nó `usb`; LAN9514 continua no caminho de transporte legado que o DWC2 constrói diretamente e não é publicado de novo, evitando dois drivers abrirem os mesmos endpoints.
- LAN7800 é associado por VID/PID USB `0424:7800` a `LAN7800USBDriver`, usando `SMSC9514FamilyTransport` sobre os pipes do IOUSBFamily.
- `AppleUSBHub` não está no conjunto atual. O padrão agora mantém a enumeração interna do DWC2 ativa; ela percorre os hubs onboard e publica os dispositivos downstream elegíveis, sem entregar os hubs a um segundo enumerador.
- A ponte selecionada para o build usa a API síncrona do PureDarwin fixado. Ela não anuncia uma UIM Apple assíncrona nem isochronous; a integração de transferências em fila, cancelamento concorrente e aproveitamento do mecanismo parked-IN ainda exige desenho/testes específicos sem contrariar o contrato da release.
- A execução GitHub Actions PR #735, no commit `79d1c860797cfaa378de1061a4f40b6b39b17941`, concluiu com sucesso a construção da imagem bootstrap PureDarwin BCM2837 e publicou o artefato de 1.208.174.135 bytes. A composição Nix inclui o target dedicado e a Kernel Collection BCM2837; portanto, o gate de build está aprovado. Isso não prova boot físico, matching IOKit, transferência USB, HID nem link Ethernet.
- O teste QEMU com `usb-net` genérico não é teste do LAN9514 nem do LAN7800 físico.

## Implementação necessária

1. Executar validação em placa do KEXT separado BCM2837DWC2 já compilado pelo CI, contra a reconstrução síncrona IOUSBController do commit PureDarwin pinado; não tratar IOUSBControllerV2 histórico como contrato de UIM desta imagem e não introduzir dependências de alto nível no platform expert.
2. Inspecionar o artefato e confirmar em execução as dependências explícitas para IOUSBFamily, IONetworkingFamily e PDArmPlatformExpert e o ownership do host DWC2, UIM e drivers Ethernet.
3. Validar a personality FDT do nó DWC2 e confirmar `reg`, IRQ, clocks, DMA e limites físicos em cada DTB de placa.
4. Integrar root port, hub interno e enumeração com um único dono de endereços USB. Publicar devices/interfaces via IOKit sem duplicar enumeração.
5. Fechar control, bulk, interrupt, split transactions, endpoints, ZLP, NAK/NYET, STALL, timeout, reset e recovery na API síncrona efetivamente usada. Separar explicitamente a futura fila assíncrona/parked-IN: ela não pode ser declarada integrada apenas porque o engine DWC2 já possui primitivas async. Cancelamento deve corresponder às garantias reais do contrato síncrono e do ciclo de vida IOKit. Isochronous só deve ser anunciado se estiver realmente implementado e testado.
6. Resolver a limitação de canais compartilhados RX/TX e agendamento periódico de endpoints; não deixar o teclado, mouse ou rede bloquear um ao outro.
7. Integrar class drivers oficiais para HID e composite; validar teclado, mouse, hubs e armazenamento USB.
8. Separar LAN9514 e LAN7800 por VID/PID/interface e protocol driver. Confirmar MAC, OTP/mailbox, PHY, autonegociação, flow control, filtros e contadores.
9. Registrar interfaces no BSD/IONetworkStack e validar configd, DHCP, DNS e sshd.
10. Fechar hot-plug, unplug, device reset, controller recovery e stop/restart sem callbacks para objetos liberados.

## Testes obrigatórios

- Testes de host-controller e enumeração em QEMU para o caminho USB genérico, reconhecendo os limites do modelo.
- Pi 2 v1.2 e Pi 3B: LAN9514 real, portas USB, HID, armazenamento, DHCP, tráfego bidirecional e stress de bulk com captura de contadores.
- Pi 3B+: LAN7800 real, hubs, HID, PHY, duplex/flow control, DHCP e stress de transferência.
- Todos: boot sem cabo, sem periférico USB e com hub externo; desconexão e recuperação; múltiplos dispositivos simultâneos.
- Validar que a ausência ou falha do USB não impede boot do SD/rootfs.

## Critério de conclusão

USB só estará concluído quando o host e UIM estiverem no bundle da imagem, IOUSBFamily conseguir fazer matching normal, os dispositivos de classe funcionarem e LAN9514/LAN7800 passarem testes físicos em seus respectivos modelos. Código-fonte presente ou build isolado não basta.
