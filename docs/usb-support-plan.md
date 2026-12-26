# Plano USB — DWC2, IOUSBFamily e Ethernet Raspberry Pi

## Arquitetura correta

O BCM2837 usa o host Synopsys DesignWare USB 2.0 OTG (DWC2). O driver local `BCM2837DWC2` é o mecanismo de baixo nível: MMIO, reset, FIFO, canais, DMA, IRQ, transferências e enumeração. Ele não herda de `IOUSBController`.

A ponte para o IOKit USB é `BCM2837USBHostController : IOUSBControllerV2`. Ela implementa o UIM esperado pelo IOUSBFamily e publica nubs `IOUSBDevice` para que os drivers USB oficiais possam fazer matching. Portanto, a arquitetura pretendida usa IOUSBFamily; a frase antiga no cabeçalho DWC2 que dizia que IOUSBFamily havia sido rejeitado estava desatualizada e foi corrigida.

O código ainda tem caminhos especiais de Ethernet: `SMSC9514Ethernet` é iniciado pelo DWC2 através de `SMSC9514USBTransport`; LAN7800 tem `LAN7800USBDriver` separado. Esses caminhos não devem ser considerados um único driver genérico nem suporte completo de Ethernet.

## Hardware

- Pi 2 v1.2 e Pi 3B: Microchip SMSC LAN9514 (USB 0424:ec00), hub USB 2.0 de quatro portas e MAC/PHY 10/100.
- Pi 3B+: LAN7515 com função LAN7800 (USB 0424:7800), hub USB e MAC/PHY gigabit que negocia até 1 Gbit/s internamente; o caminho USB 2.0 do BCM2837 limita a taxa real.
- Todos: DWC2 é o host controller e ponto único de dependência para dispositivos USB onboard e externos.

## Estado real na branch

- Os fontes DWC2, enumeração, `IOUSBControllerV2`, transporte SMSC, LAN9514, LAN7800 e testes estão no repositório.
- O novo patch `puredarwin-bcm2837-xnu-usb.patch` cria um KEXT próprio, `BCM2837DWC2.kext`, sob `USB/BCM2837DWC2`; ele não adiciona dependências de USB/rede ao `PDArmPlatformExpert`.
- A opção CMake `PD_ENABLE_BCM2837` é ativada somente pela composição Nix da imagem Pi. O novo KEXT declara dependências explícitas de IOUSBFamily, IONetworkingFamily e PDArmPlatformExpert (provedor do mailbox), além dos diretórios de headers necessários.
- O KEXT separado é incluído tanto no conjunto instalado quanto na Kernel Collection BCM2837, junto de IOUSBFamily, IONetworkingFamily, IOHIDFamily e drivers USB de classe selecionados.
- A personality FDT do DWC2 usa o nó `usb`; LAN9514 continua no caminho de transporte legado que o DWC2 constrói diretamente e não é publicado de novo, evitando dois drivers abrirem os mesmos endpoints.
- LAN7800 é associado por VID/PID USB `0424:7800` a `LAN7800USBDriver`, usando `SMSC9514FamilyTransport` sobre os pipes do IOUSBFamily.
- `AppleUSBHub` não está no conjunto atual. O padrão agora mantém a enumeração interna do DWC2 ativa; ela percorre os hubs onboard e publica os dispositivos downstream elegíveis, sem entregar os hubs a um segundo enumerador.
- A nova integração ainda precisa passar pela compilação CI e pelos testes físicos. A presença no CMake/personality não prova que o driver inicia ou que a rede funciona em placa real.
- O teste QEMU com `usb-net` genérico não é teste do LAN9514 nem do LAN7800 físico.

## Implementação necessária

1. Validar a integração inicial do KEXT `BCM2837DWC2` separado, usando os headers e APIs do XNU 12377/IOUSBFamily pinado, sem introduzir dependências de alto nível no platform expert.
2. Confirmar no artefato compilado as dependências explícitas para IOUSBFamily, IONetworkingFamily e PDArmPlatformExpert e o ownership do host DWC2, UIM e drivers Ethernet.
3. Validar a personality FDT do nó DWC2 e confirmar `reg`, IRQ, clocks, DMA e limites físicos em cada DTB de placa.
4. Integrar root port, hub interno e enumeração com um único dono de endereços USB. Publicar devices/interfaces via IOKit sem duplicar enumeração.
5. Fechar control, bulk, interrupt, split transactions, async IN, endpoints, ZLP, NAK/NYET, STALL, timeout, cancelamento, reset e recovery. Isochronous só deve ser anunciado se estiver realmente implementado e testado.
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
