# Boot em QEMU: evidência, defeitos corrigidos e limites

Data: 28-12-2026. PureDarwin `bc192982`, xnu-loader `19a56ca`, U-Boot v2026.10, QEMU 8.2.2 `raspi3b`.

## O que foi comprovado

`tools/qemu_boot_test.py` inicializa a imagem produzida pelo script de build, com U-Boot, loader EFI, Kernel Collection e raiz reais. Ele entra no shell, confere 4 CPUs e o configd, grava 1 MiB no cartão, reinicia e confere a soma do arquivo. A CI o executa com os três DTBs de firmware (Pi 2B, 3B e 3B+).

| Item | Resultado em QEMU |
|---|---|
| XNU 12377 RELEASE BCM2837, console mini-UART | passa |
| 4 Cortex-A53 via spin table, IPI por mailbox QA7 | passa |
| QA7, ARMCTRL em cascata, timer por FIQ | passa |
| Cartão no SDHOST, GPT, raiz ext4 com journal | passa |
| launchd, getty, login, zsh, notifyd, configd | passa |
| DWC2: hub, teclado HID digitando no console HDMI | passa (teste manual) |
| Console no framebuffer (`gopconsole=1`) | passa (teste manual) |
| `reboot` e `halt` pelo watchdog do BCM2835 | passa |

## O que isto não prova

- O boot físico está registrado à parte, na seção "Primeiro boot físico". O QEMU recebe U-Boot e DTB na linha de comando: `start.elf`, `config.txt` e a escolha do DTB pelo firmware ficam de fora.
- O `raspi3b` modela uma única placa. Passar o DTB do 3B+ ou do 2B testa a seleção de drivers pelo FDT, não o hardware dessas placas.
- LAN9514 e LAN7515/LAN7800 não existem no QEMU. Os drivers compilam e carregam; link, DHCP e tráfego nunca foram exercitados.
- Cache, ordenação de memória, DMA e temporização do cartão são idealizados. Defeitos dessas classes só aparecem na placa.
- Wi-Fi, Bluetooth, áudio PWM, VCHIQ, V3D e AppKit não estão na imagem.

## A parada depois de `MCFG: not found in ACPI`

`MCFG` não era a causa. O loader terminava o trabalho, chamava `ExitBootServices` com sucesso e saltava para o XNU. O kernel morria antes de ter console, por isso nada aparecia. Os defeitos 1 e 2 abaixo bastam para explicar a captura do Pi 3B+, pois não dependem do emulador; o boot físico de 28-12-2026 passou desse ponto.

## Defeitos encontrados, na ordem em que apareciam

| # | Sintoma | Causa | Correção |
|---|---|---|---|
| 1 | Kernel mudo após o salto; salto para `0x219cf0` | A Kernel Collection era ligada fora de `ARM64_KC_BASE`. `arm_init` não achava o cabeçalho e não aplicava nenhum dos cerca de 86 mil fixups | `-kc-base fffffff006000000`, como as outras placas de 4 KiB |
| 2 | Panic `gDramBase/gDramSize not initialized` | O pmap tratava DRAM em endereço físico 0 como não inicializada | Testar só `gDramSize` |
| 3 | Laço infinito em `IODTMapOneInterrupt` | O patch do loader pulava a herança de `interrupt-parent` | Gravar a propriedade herdada |
| 4 | `com.apple.kpi.bsd not found` | KPIs procurados num diretório vazio | Usar a árvore do XNU, como `kc-arm64.nix` |
| 5 | Panic em `OSMetaClass::postModLoad` | `kc-builder` resolve só símbolos de kexts anteriores; `PDArmPlatformExpert` vinha antes de `IOStorageFamily` | Ordem corrigida e verificada no build |
| 6 | Nenhum periférico com registradores | `DefaultCompare` subtraía `UInt32`; em barramento de uma célula o resultado nunca era negativo | Alargar para 64 bits antes de subtrair |
| 7 | `Volumes found: none` | O cartão está no SDHOST (`mmc@7e202000`), fora do build | `BCM2837SDHost` incluído e dono padrão do cartão |
| 8 | CPUs 1 a 3 paradas | `IOMemoryDescriptor` trata o endereço físico 0 como inválido | Mapear a spin table com `ml_io_map` |
| 9 | Panic aleatório com 4 CPUs | A identificação da placa tomava uma trava bloqueante dentro de interrupção | Guardar a resposta na primeira chamada |
| 10 | Panic ao carregar o kext USB | Herança de `IOUSBHubPolicyMaker`, declarada e não implementada na família fixada | Classe removida; o build recusa superclasse não resolvida |
| 11 | Erro de pipe a cada segundo com teclado parado | NAK de endpoint de interrupção virava erro | Esperar dados, abort ou fechamento, como o xHCI upstream |
| 12 | Panic `pmap_recycle_page` ao usar o shell | Sem `/peripheral-base`, `PDBcm2835IC` escrevia em `0x2000b000` (BCM2835), que aqui é RAM | O loader publica `0x3f000000` |
| 13 | Nada digitável no login | `serial=1` é só saída | `serial=3 gopconsole=1 serial_video_mirror=1` |
| 14 | `reboot` travava | O Pi não tem PSCI | Watchdog do BCM2835, partição 63 para desligar |

Os itens 2 e 6 são defeitos do XNU do PureDarwin que valem ser enviados ao projeto.

## Primeiro boot físico: Pi 3B+, 28-12-2026

Evidência: uma foto do monitor HDMI, enviada pelo responsável pelo projeto. Só o fim do log está visível.

| Observado | Conclusão |
|---|---|
| `Darwin/arm64 (localhost) (console)` e prompt `#` | Firmware, U-Boot, loader, XNU, raiz ext4, launchd e getty funcionam na placa |
| Texto no monitor | Console HDMI funciona |
| `Got boot device = .../sdhci@7E300000/BCM2837SDHCI` | A raiz veio do Arasan, o caminho reserva. O SDHOST não assumiu o cartão; **o motivo ficou acima da área visível** |
| `hub at address 2 has 3 ports`, `enumeration complete, 2 device(s)` | Os dois hubs do LAN7515 enumeram; a função LAN7800 não apareceu |

Defeito 15: cada porta de hub era lida uma única vez, 100 ms depois de energizada. Um dispositivo que conecta mais tarde nunca era visto. Em QEMU, um teclado ligado 0,4 s depois das portas reproduz as mesmas linhas da foto. Agora as portas são relidas por 1 s, ou por até 5 s no hub interno do LAN7515, e o log mostra o estado delas se o LAN7800 não surgir. A correção passou em QEMU; **falta confirmar na placa que essa era a causa.**

Sem evidência ainda: digitação, quatro CPUs, gravação no cartão, `reboot` e Ethernet na placa. Dispositivos USB ligados depois do boot continuam sem ser detectados.

## Roteiro do próximo teste físico (Pi 3B+)

1. Gravar `puredarwin-rpi3.img` num cartão SDHC/SDXC (o driver SDHOST não aceita SDSC, até 2 GB).
2. Ligar um adaptador serial de 3,3 V: GPIO14 (TX), GPIO15 (RX) e GND, 115200 8-N-1.
3. Ligar teclado USB e cabo de rede **antes** de energizar a placa.
4. No terminal, registrar a saída de `dmesg | grep SDH`, `dmesg | grep -E "DWC2|LAN7800"`, `ifconfig -a` e `sysctl hw.ncpu`.
5. Depois, `reboot`, e conferir que a placa volta ao prompt.
6. Se parar, a última linha do serial indica a etapa; `cpus=1` no `EFI/BOOT/boot-args.txt` separa problemas de SMP, e `wifi=0` devolve o cartão ao controlador Arasan. Sem esse argumento, se o SDHOST não conseguir usar o cartão, o Arasan assume sozinho; os dois caminhos foram testados em QEMU.

## Como repetir

```sh
python3 tools/qemu_boot_test.py \
  --image build/puredarwin-2026-rpi3-boot/puredarwin-rpi3.img \
  --uboot build/puredarwin-2026-rpi3-boot/u-boot.bin \
  --dtb build/raspberrypi-firmware/bcm2710-rpi-3-b.dtb
```

## Referências usadas

- Fontes fixadas do PureDarwin 2026.12.1: `arm_init.c`, `MakeInc.def.in`, `IODeviceTreeSupport.cpp`, `kc-arm64.nix`, `boards.nix`, `PDBcm2835IC.cpp`, `RavynXHCIUSBBus.cpp`.
- `kc-tools` `05e5ed6a`: ordem de ligação em `kc_builder.c`.
- FreeBSD r362489, [reboot do Raspberry Pi pelo watchdog](https://lists.freebsd.org/pipermail/svn-src-all/2020-June/199181.html), e NetBSD [`bcm2835_pmwdog.c`](https://nxr.netbsd.org/xref/src/sys/arch/arm/broadcom/bcm2835_pmwdog.c): registradores PM_RSTC, PM_RSTS e PM_WDOG.
- DTBs oficiais do Raspberry Pi no commit de firmware `9e4cd259`.
