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

# Pacotes: gerenciador de programas de terminal

Avaliação do pedido de 29/12/2026: um gerenciador próprio, com programas de terminal já compilados para o Pi 2B v1.2, 3B e 3B+. Etiqueta sugerida no catálogo: `PACOTES`. **Situação: avaliado, não implementado.** Fica em pacote próprio e não segura a imagem do sistema.

## Recomendação

Fazer um gerenciador pequeno sobre peças que o PureDarwin já tem:

- **Compilar** com as receitas Nix do PureDarwin, na CI. O Raspberry nunca compila nada.
- **Empacotar** no formato `.pkg`, que os comandos `installer` e `pkgutil` da imagem atual já entendem.
- **Hospedar** em Releases do GitHub deste repositório, com um índice assinado.
- **Criar** só o que falta: baixar, conferir a assinatura, resolver dependências, atualizar e remover.

Um só conjunto de pacotes serve às três placas, porque todas têm o processador Cortex-A53 de 64 bits.

## O que foi testado

Imagem do commit `464be10`, com os programas copiados para `/opt`, no QEMU 11.1.2 comum (`raspi3b`), usando o DTB do 3B+ e o do 2B v1.2. Os resultados foram iguais nos dois. O DTB do 3B não foi usado. **Nada foi testado em uma placa.**

| Programa | Resultado | Download (xz) | Instalado |
|---|---|---|---|
| nano 9.1 | Abre (`--version`) | 0,3 MB | 2 MB |
| less 692 | Abre (`--version`) | 0,2 MB | 1 MB |
| htop 3.5.1 | Abre (`--version`) | 0,2 MB | 1 MB |
| curl 8.21.0 | Abre (`--version`); a rede não foi testada | 2 MB | 10 MB |
| vim 9.2 | Abre (`--version`) | 5,5 MB | 31 MB |
| git 2.54.0 | Abre; `git log` parou porque o `less` não estava no caminho dos comandos | 7,1 MB | 45 MB |
| openssh 10.4p1 | Abre (`ssh -V`); nenhuma conexão foi feita | 9,1 MB | 86 MB |
| python 3.13.14 | Executa código com `ssl`, `sqlite3` e `hashlib` | 27,8 MB | 135 MB |

Os oito somam cerca de 52 MB de download e 311 MB instalados. A imagem tem cerca de 880 MB livres.

A primeira abertura foi lenta no emulador: de 1 a 3 s nos menores, 24 s no curl e de 34 a 38 s no Python, com dois emuladores ligados ao mesmo tempo. Esses tempos não preveem os da placa.

## O que já existe e o que falta

| Peça | Situação | Fonte |
|---|---|---|
| Receitas ARM64 | Prontas para os oito acima e também para wget, jq, tree, zip, unzip, openrsync, sqlite, perl, make, cmake e ffmpeg (estes não testados) | `nix/pd/packages/`, conjunto `pd.arm64` |
| Programas já compilados | git, curl, openssh, python e nano vieram prontos do cache do PureDarwin. vim, htop e less foram compilados aqui | `hydra.lab004.dev`, já usado pela nossa CI |
| Instalar `.pkg` e registrar os arquivos | Na imagem atual | `/usr/sbin/installer`, `/usr/sbin/pkgutil` |
| Remover | Falta: `pkgutil --forget` apaga só o registro, não os arquivos | `AppInstall/pkgutil.c` |
| Baixar | Falta: a imagem não traz curl nem wget | conferido na imagem |
| Índice, dependências e atualização | Faltam | |
| Pasta própria | Falta: git e Python precisaram de variáveis para rodar fora de `/usr`. É preciso compilar já com o caminho final | teste acima |

## Opções comparadas

| Opção | A favor | Contra | Decisão |
|---|---|---|---|
| **Gerenciador próprio, com `.pkg`** | Usa receitas, instalador e registro que já existem; leve na placa | Precisa ser escrito e mantido | **Recomendada** |
| **Nix na placa** | Volta à versão anterior; o `pd-update` do PureDarwin já o usa | O PureDarwin só inclui o Nix nas imagens x86_64: não está no conjunto ARM64 nem na nossa imagem, que teria de passar a usar `/nix/store` | Rever quando houver Nix ARM64 no PureDarwin |
| **pkgsrc** | Mais de 25 mil programas no acervo e gerenciador pronto (`pkgin`) | Os binários ARM64 são para macOS 15.5 ou mais novo. O próprio pkgsrc diz não ser claro se funciona em Darwin sem macOS, e a compilação cruzada só funciona para NetBSD | Fonte de correções |
| **MacPorts** | Acervo grande | Os instaladores são para macOS. Para compilar, pode pedir as ferramentas da Apple | Fonte de correções |

**Binários prontos de macOS não servem como base.** Os compiladores para Mac com chip Apple usam instruções que o Cortex-A53 não tem. No Python 3.13 para macOS do cache do Nix há mais de mil delas (`casal`, `ldadd` e outras), e o programa pararia ao chegar a uma. As receitas do PureDarwin compilam para um processador mais antigo (`-mcpu=apple-a10`); nos executáveis principais dos oito programas não encontrei nenhuma.

## Programas do Debian, Ubuntu e FreeBSD

O PureDarwin tem o `elftrans`, que abre programas de Linux sem recompilar. Ele não está na nossa imagem. No mesmo teste, com pacotes ARM64 oficiais do Ubuntu 24.04:

| Programa do Ubuntu | Resultado |
|---|---|
| `hello` | `Hello, world!` |
| `tree` | Listou a pasta corretamente |
| `busybox-static` | Não abriu: o endereço fixo `0x400000`, que ele exige, já estava ocupado |

Portanto, uma parte dos programas de Linux pode rodar, mas isso ainda não é suporte geral a `.deb`:

- As bibliotecas de Linux de cada programa também precisam ser instaladas. No teste, copiei a `libc6` à mão.
- O kernel escreveu uma linha no console a cada chamada de sistema desses programas (`User BRK`). Isso atrasa e polui a tela, e precisa ser desligado.
- O `elftrans` é só para Linux. Pacotes do FreeBSD precisam ser recompilados.

Sugestão: tratar como etapa separada, `PACOTES-LINUX`, depois do gerenciador.

## Como seria usar

Nome provisório do comando: `pacote`. Nenhum exemplo precisa da tecla `|`.

| Comando | O que faz |
|---|---|
| `pacote buscar editor` | Procura no índice |
| `sudo pacote instalar git` | Baixa, confere a assinatura e instala o git e o less |
| `sudo pacote atualizar` | Atualiza só o que mudou |
| `sudo pacote remover git` | Remove os arquivos registrados |
| `pacote listar` | Mostra o que está instalado |

- **Pasta:** `/opt/puredarwin`, separada do sistema, para uma imagem nova não se misturar com os programas.
- **Segurança:** o índice é assinado na CI e traz o SHA-256 de cada pacote. A chave pública vai na imagem. A assinatura inválida impede a instalação.
- **Falha no meio:** o pacote é preparado em uma pasta temporária e só entra em uso quando está completo.
- **Sem internet:** também instala um `.pkg` copiado para a partição FAT do cartão.
- **Privacidade:** o comando não envia nome, modelo, número de série nem lista de programas.

## Hospedagem

Releases do GitHub: até 1.000 arquivos por release, cada um com menos de 2 GiB, sem limite declarado de tráfego. O GitHub Pages serve só para a página do catálogo, porque tem limite de 1 GB e 100 GB por mês. As licenças GPL (git, nano, less, htop) exigem publicar também o código-fonte correspondente.

## Limites de cada modelo

| | Pi 2B v1.2 | Pi 3B | Pi 3B+ |
|---|---|---|---|
| Processador | Cortex-A53, 900 MHz | Cortex-A53, 1,2 GHz | Cortex-A53, 1,4 GHz |
| Memória | 1 GB | 1 GB | 1 GB |
| Rede com fio | 100 Mb/s | 100 Mb/s | até 300 Mb/s (via USB 2.0) |
| Wi-Fi da placa | Não tem | 2,4 GHz | 2,4 e 5 GHz |
| Efeito nos pacotes | Precisa de cabo ou do cartão; o mais lento | Os mesmos pacotes | Os mesmos pacotes; o mais rápido |

- **Memória:** o sistema enxergou 832 MB no emulador, divididos com a área de trabalho. Compilar programas grandes na placa não é viável.
- **Cartão:** a partição do sistema tem cerca de 1,8 GB, seja qual for o tamanho do cartão. Não encontrei uma etapa que a aumente. Antes de oferecer muitos programas, ela precisa crescer sozinha na primeira partida.
- **Pi 2B v1.0 e v1.1:** fora, porque são de 32 bits.

## Etapas, se aprovado

| Etiqueta | Entrega | Teste automático que entra junto |
|---|---|---|
| `PACOTES-CARTAO` | Partição do sistema cresce até o fim do cartão | Cartão de 4 GB no emulador, com o espaço conferido após a partida |
| `PACOTES-RECEITAS` | Os oito programas, compilados para `/opt/puredarwin`, em `.pkg` | Uso real de cada um: gravar arquivo, clonar, conectar, baixar |
| `PACOTES-INDICE` | Índice assinado e publicação pela CI | Índice ou pacote alterado tem de ser recusado |
| `PACOTES-COMANDO` | Buscar, instalar, atualizar, remover e listar | Ciclo completo nos três DTBs, com queda de rede no meio |
| `PACOTES-LINUX` | `elftrans` com bibliotecas de Linux | `hello`, `tree` e `busybox` do Ubuntu |

Ordem dos programas: primeiro os oito testados; depois wget, jq, tree, zip, unzip, openrsync, sqlite, make, perl e ffmpeg. tmux, mc, Node.js, Ruby e Lua não têm receita no PureDarwin e exigiriam adaptação.

## Referências

- PureDarwin, commit `bc192982c6630fb340769a385f0df447b0c4cb60`: `nix/pd/packages/`, `nix/pkgs/toolchain/toolchain.nix`, `nix/pkgs/base/pd-update/`, `src/Userspace/Argon/AppInstall/` e `src/Tools/elftrans/`.
- pkgsrc: [<kbd>binários para macOS</kbd>](https://pkgsrc.smartos.org/install-on-macos), [<kbd>Darwin e macOS</kbd>](https://wiki.netbsd.org/pkgsrc/macos_porting_notes/) e [<kbd>compilação cruzada</kbd>](https://ftp.netbsd.org/pub/pkgsrc/current/pkgsrc/doc/HOWTO-use-crosscompile).
- MacPorts: [<kbd>instalação</kbd>](https://www.macports.org/install.php).
- GitHub: [<kbd>limites de Releases</kbd>](https://docs.github.com/en/repositories/releasing-projects-on-github/about-releases) e [<kbd>limites do Pages</kbd>](https://docs.github.com/en/pages/getting-started-with-github-pages/github-pages-limits).
- Raspberry Pi: [<kbd>2 Model B</kbd>](https://www.raspberrypi.com/products/raspberry-pi-2-model-b/), [<kbd>3 Model B+</kbd>](https://www.raspberrypi.com/products/raspberry-pi-3-model-b-plus/) e [<kbd>documentação das placas</kbd>](https://www.raspberrypi.com/documentation/computers/sbcs.html).
- Ubuntu 24.04 ARM64: `hello` 2.10-3build1, `tree` 2.1.1-2ubuntu3 e `busybox-static` 1:1.36.1-6ubuntu3.
