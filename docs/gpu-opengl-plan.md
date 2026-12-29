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

# VideoCore IV / V3D — integração Darwin e AppKit

As três placas alvo usam VideoCore IV/V3D na família BCM2837. O driver deve compartilhar o caminho do SoC e obter endereços, interrupções e reservas de memória exclusivamente do FDT de cada placa.

## Camadas

1. Driver IOKit `BCM2837V3D`, com ciclo de vida correto de MMIO, IRQ, DMA e energia.
2. Alocação, mapeamento e sincronização de buffers segundo os contratos do XNU/IOKit.
3. Interface user client com ABI Darwin 25, validada contra os headers públicos do próprio driver.
4. Integração gráfica somente por frameworks e serviços oficiais disponíveis no PureDarwin ARM64, preservando os contratos de Apple AppKit e do WindowServer.
5. Aplicações AppKit usando o caminho gráfico que o sistema oficial realmente disponibilizar.

## Limites de escopo

- Xorg, X11, GLX, GNUstep GUI, Mesa e libdrm não são substitutos de Apple AppKit. Mesa e libdrm só estão na imagem como dependências de ligação dos binários do PureDarwin, sem aceleração.
- Não portar uma pilha Linux DRM para a imagem de produção apenas para fazer uma demonstração OpenGL.
- Se o PureDarwin ARM64 não oferecer ainda uma API gráfica oficial capaz de usar V3D, registrar essa lacuna como pendência; não declarar aceleração gráfica concluída.
- Não assumir que o driver compila porque seus fontes estão na árvore.
- Não duplicar a implementação por Pi 2 v1.2, Pi 3B e Pi 3B+ quando o bloco V3D for idêntico.

## Validação

Validar separadamente:
- compilação do driver e inclusão real no Kernel Collection;
- matching IOKit, IRQ, DMA, buffers, mapeamentos e encerramento;
- ABI do user client e validação de command lists;
- integração com a API gráfica oficial, somente quando existir no PureDarwin ARM64;
- renderização acelerada em hardware em cada uma das três placas.

Renderização por software, emulador, testes de parser e aceitação de command lists não comprovam aceleração V3D física.
