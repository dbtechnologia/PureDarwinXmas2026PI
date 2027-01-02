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

# Proveniência de fontes Darwin 25

O kernel e o userland deste produto devem corresponder a PureDarwin 2026.12.1 / Darwin 25.5.0 / XNU 12377.121.6.

Toda alteração deve ser conferida contra os headers, APIs, ABI ARM64 e regras de build da revisão efetivamente fixada pelo script de imagem. O número de versão do projeto, os commits de origem e os checksums dos artefatos devem constar no manifest da imagem.

A compatibilidade de hardware é limitada a Raspberry Pi 2 Model B v1.2, Raspberry Pi 3 Model B e Raspberry Pi 3 Model B+.
