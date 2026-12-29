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

# Canivete: aplicativos x86_64 no Raspberry Pi

Avaliação do pedido de 28/12/2026: traduzir sozinho os aplicativos x86_64, já na instalação, nos três modelos. Etiqueta no [<kbd>catálogo</kbd>](catalog.md): `CANIVETE`. **Situação: adotado. Entra depois, em pacote próprio, e não segura a imagem do sistema.**

## Conclusão

A ideia é viável e não precisa começar do zero. O PureDarwin já traz a base, o PDPolyglot, que usa o tradutor FEXCore. Ela não abria nos Raspberry Pi. Com uma adaptação pequena, programas x86_64 de terminal rodaram no emulador, com resultado correto. Aplicativos com janela ainda não rodam.

- **Um só tradutor serve para os três modelos.** Pi 2B v1.2, 3B e 3B+ têm o mesmo processador Cortex-A53 de 64 bits.
- **Nem todo aplicativo precisa dele.** Um aplicativo universal traz também a parte ARM64, e o kernel a escolhe sozinho. Traduzir esse aplicativo o deixaria mais lento. O Canivete serve só para o que existe apenas em x86_64.
- **Converter tudo na instalação não basta.** Um aplicativo pode carregar ou gerar código enquanto roda. Por isso o Rosetta 2 combina tradução guardada em disco com tradução durante a execução, e o Canivete deve fazer o mesmo.

## O que foi testado

Emulador QEMU `raspi3b`, kernel BCM2837 do commit `8f2a765`, em 29/12/2026 (UTC). Nada foi testado em uma placa.

| Teste | Resultado |
|---|---|
| PDPolyglot como vem do PureDarwin | Não abre: `cannot map the x86_64 commpage at 0x7fffffe00000` |
| `translated`, depois da adaptação | `compiled for x86_64, hw.machine x86_64, sysctl.proc_translated 1`. A primeira execução levou 57 s |
| `toybox` x86_64: `uname`, `ls`, `seq` | Corretos, de 4,7 a 5,3 s cada, quase tudo para iniciar |
| `toybox` x86_64: SHA-256 de um arquivo de 365 KB | Igual ao calculado por um programa nativo; 5,0 s |

Os tempos são do emulador e não preveem os da placa.

## Por que não abria, e a adaptação

O Cortex-A53 não trabalha com páginas de 16 KB. O kernel destas placas usa páginas de 4 KB, com 39 bits de endereço para cada programa. O PDPolyglot conta com os 47 bits do kernel de 16 KB, porque a `libSystem` x86_64 lê uma página de dados do sistema (commpage) no endereço fixo `0x7fffffe00000` (`vm_map_pdpolyglot_extend`, em `osfmk/vm/vm_map.c`).

| Onde | Mudança |
|---|---|
| `runtime/Runtime.h`, `X86CommpageBase` | `0x7ffe00000`, dentro dos 39 bits |
| `dyld`, `libsystem_malloc`, `libsystem_kernel`, `libsystem_pthread` e `libdispatch` x86_64 | O mesmo endereço novo. No teste, trocado nos arquivos prontos; na versão definitiva, em `_COMM_PAGE64_BASE_ADDRESS` ao compilar |
| Boot-args | `pdpolyglot=1` |

Os aplicativos leem essa página pela `libSystem`, que é do próprio PureDarwin. Por isso eles não precisam de alteração.

## O que falta para aplicativos comuns

| Etiqueta | Falta hoje | Solução | Fonte |
|---|---|---|---|
| `CANIVETE-THREADS` | Só uma thread. Todo aplicativo com janela usa várias | Criar as threads do programa no FEXCore, com a pilha e os dados de cada uma | `common/Calls.cpp`, `SYS_bsdthread_register` |
| `CANIVETE-SINAIS` | Sinais são aceitos, mas nunca chegam ao programa | Entregar o sinal com o estado x86_64 reconstruído | `common/Calls.cpp`, `SYS_sigaction` |
| `CANIVETE-MEMORIA` | A ordem de memória do x86 está desligada, o que só é seguro com uma thread | Ligar a emulação do FEXCore. O Cortex-A53 não tem LSE nem LRCPC, então ela custa barreiras | `runtime/Main.cpp`, `CONFIG_TSOENABLED`; `hw.optional.arm.FEAT_LSE: 0` |
| `CANIVETE-BIBLIOTECAS` | Só a `libSystem`, a `libobjc` e a `libc++` existem em x86_64 | Incluir o AppKit e os outros frameworks que o PureDarwin já compila para PCs, com cache próprio | `nix/pkgs/apps/pdpolyglot.nix`, `x86Libraries` |
| `CANIVETE-CACHE` | Tudo é traduzido de novo a cada abertura | Guardar o código traduzido e prepará-lo na instalação | `FEXCore/Source/Interface/Core/CodeCache.cpp` |
| `CANIVETE-PACOTE` | Não existe instalação nem aviso ao usuário | Pacote do sistema que o instalador aciona ao encontrar um aplicativo só x86_64 | `src/Userspace/Argon/AppInstall` |

Limites que continuam mesmo com tudo pronto: 1 GB de memória nas três placas, sem instruções AVX nesta versão do tradutor e sem Metal, porque não há aceleração gráfica.

## O que aproveitar do Rosetta

| | Rosetta 1 (PowerPC para Intel) | Rosetta 2 (Intel para ARM64) | Canivete |
|---|---|---|---|
| Quando traduz | Enquanto o programa roda | Antes, guardando em disco, e enquanto roda | Os dois, com o preparo na instalação |
| Quem aciona | O sistema, sem ação do usuário | O kernel, sem ação do usuário | O kernel, pelo caminho que o PDPolyglot já usa |
| Ordem de memória | Não se aplica | O processador da Apple tem um modo próprio | Barreiras, mais lentas |

O código do Rosetta é fechado: ele serve como modelo de funcionamento, não como fonte. A Apple informa que o macOS 27 é a última versão com Rosetta para aplicativos em geral, e os aplicativos mantidos tendem a trazer a parte ARM64.

## Nome e logotipo

Nome escolhido: **Canivete**. O logotipo será um canivete com várias ferramentas, desenho próprio, sem a cruz em escudo que é marca registrada de fabricantes suíços.

## Referências

- PureDarwin, `src/Userspace/Compat/pdpolyglot`, `nix/pkgs/apps/pdpolyglot.nix` e `bsd/kern/kern_exec.c` (`pdpolyglot_redirect`), no commit fixado pelo script de build.
- [<kbd>FEX-Emu</kbd>](https://github.com/FEX-Emu/FEX), licença MIT.
- Apple, [<kbd>processo de tradução do Rosetta 2</kbd>](https://support.apple.com/guide/security/secebb113be1/web) e [<kbd>fim do suporte ao Rosetta</kbd>](https://developer.apple.com/news/?id=w5ngl9k2).
- [<kbd>Box64</kbd>](https://github.com/ptitSeb/box64): descartado, porque só executa programas de Linux.
