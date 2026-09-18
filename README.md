# PCSXR 1.9.95 — Recuperação, Correções e Validação no Semp Toshiba STI IS 1412

## Visão geral

Este projeto documenta a recuperação, correção, compilação, instalação e validação do **PCSXR 1.9.95** em um notebook **Semp Toshiba STI IS 1412**, executando **Mageia 10 x86_64**.

O trabalho também investiga experimentalmente a utilização de **VA-API H.264** no subsistema gráfico Intel da máquina, com foco na família **G4X/GL40** e no driver `i965`.

O projeto é dividido em duas frentes:

1. **PCSXR 1.9.95** — recuperação e validação funcional.
2. **VA-API H.264** — investigação experimental do caminho de decodificação por hardware.

---

## Hardware

### Notebook

- Modelo: **Semp Toshiba STI IS 1412**
- Placa-mãe: **R40IIx Rev. 0.2**
- P/N: **37GR40000-20**
- BIOS: Phoenix
- Data da BIOS: **2009-10-14**
- Plataforma: **ICH9M / Mobile 4 Series**

### Processador

- Intel Pentium Dual-Core T4300
- 2 núcleos / 2 threads
- 2,10 GHz
- L2: 1 MiB

### Memória

- DDR2-800
- Configuração inicial documentada: aproximadamente 1,9 GiB utilizáveis

### Gráficos

- Hardware físico: **Intel Mobile 4 Series / GL40**
- GPU: **Intel GMA 4500M**
- PCI VGA: `8086:2a42`
- Driver do kernel: `i915`

O Mesa identifica o mecanismo de renderização como:

> Mesa Mobile Intel® GM45 Express Chipset (CTG)

Neste projeto, essa nomenclatura é mantida separada da identificação física do hardware: a plataforma é tratada como **GL40/Mobile 4 Series**, enquanto o Mesa utiliza a identificação da família de renderização CTG/GM45.

---

## Sistema operacional

- Mageia 10 x86_64
- XFCE
- Kernel documentado durante a fase final:
  `6.18.44-desktop-1.mga10`
- Driver gráfico: `i915`
- Mesa: `26.1.5`


---

# 1. Estado atual do projeto

| Componente | Estado |
|---|---|
| Mageia 10 | VALIDADO |
| Kernel/i915 | VALIDADO |
| Mesa/OpenGL | VALIDADO |
| XVideo | VALIDADO |
| PCSXR 1.9.95 | **RESOLVIDO E VALIDADO** |
| BIOS do PCSXR | **VALIDADO** |
| Plugins PCSXR | **VALIDADO** |
| Controles | **VALIDADO** |
| Crash Team Racing | **VALIDADO** |
| Winning Eleven 2002 | **VALIDADO** |
| FIFA Soccer 2005 | **VALIDADO** |
| DFXVideo RGB/AR24 | **RESOLVIDO E VALIDADO** |
| Exposição H.264 no `vainfo` | VALIDADO |
| Contexto H.264 G4X | IMPLEMENTADO |
| Caminho BSD | EXECUTADO |
| FFmpeg VA-API | EXECUTA |
| `pix_fmt: vaapi` | OBSERVADO |
| `0 decode errors` | OBSERVADO |
| Pixels NV12 corretos | **NÃO VALIDADO** |
| Buffer NV12 | **ZERADO** |
| ILDB / URB / VFE | INVESTIGAÇÃO |
| BSD → superfície NV12 | **INVESTIGAÇÃO PRINCIPAL** |

### Classificação utilizada

Para evitar que resultados intermediários sejam confundidos com soluções definitivas, o projeto utiliza as seguintes classificações:

- **VALIDADO** — resultado confirmado por teste ou auditoria específica.
- **RESOLVIDO E VALIDADO** — problema corrigido e confirmado em execução real.
- **IMPLEMENTADO** — alteração realizada, mas que ainda pode depender de validação adicional.
- **OBSERVADO** — comportamento efetivamente registrado durante um teste.
- **EXPERIMENTAL** — alteração ou abordagem ainda em investigação.
- **NÃO VALIDADO** — ainda não existe evidência suficiente para afirmar funcionamento correto.
- **INVESTIGAÇÃO** — problema ou componente ainda em análise.


---

# 2. Recuperação do PCSXR 1.9.95

O código-fonte do PCSXR 1.9.95 foi recuperado e adaptado para compilação no ambiente atual do Mageia 10.

O objetivo não foi reescrever o emulador, mas recuperar sua compilação e funcionamento utilizando alterações mínimas e rastreáveis.

A metodologia utilizada foi:

1. identificar o erro;
2. localizar sua origem;
3. entender a função e o contexto;
4. comparar as interfaces envolvidas;
5. realizar a menor correção necessária;
6. recompilar;
7. testar;
8. registrar o resultado.

Essa metodologia também foi utilizada anteriormente na plataforma GF8200A, que serve neste projeto apenas como referência histórica e metodológica.


## 2.1 Principais classes de correções

Foram corrigidos problemas relacionados a:

- protótipos incompatíveis;
- chamadas de funções com assinaturas antigas;
- declarações globais duplicadas;
- uso incorreto de definições em headers;
- necessidade de `extern`;
- interfaces antigas entre GUI e núcleo;
- interfaces entre plugins;
- declarações de funções ausentes;
- headers necessários para APIs modernas;
- conflitos de nomes;
- compatibilidade com bibliotecas atuais.

Entre as correções documentadas estão:

- `LoadConfig(PcsxConfig *Conf)`;
- `UpdatePluginsBIOS_UpdateGUI(...)`;
- `FindNetPlugin(...)`;
- `handlearchive(...)`;
- renomeação de `uncompress2` para `pcsxr_uncompress2`;
- correção de `OpenCdHandle(const char *dev)`;
- correções de símbolos globais nos plugins;
- inclusão de headers necessários para `wait`, `fork`, `execl` e XTest.


## 2.1 Principais classes de correções

Foram corrigidos problemas relacionados a:

- protótipos incompatíveis;
- chamadas de funções com assinaturas antigas;
- declarações globais duplicadas;
- uso incorreto de definições em headers;
- necessidade de `extern`;
- interfaces antigas entre GUI e núcleo;
- interfaces entre plugins;
- declarações de funções ausentes;
- headers necessários para APIs modernas;
- conflitos de nomes;
- compatibilidade com bibliotecas atuais.

Entre as correções documentadas estão:

- `LoadConfig(PcsxConfig *Conf)`;
- `UpdatePluginsBIOS_UpdateGUI(...)`;
- `FindNetPlugin(...)`;
- `handlearchive(...)`;
- renomeação de `uncompress2` para `pcsxr_uncompress2`;
- correção de `OpenCdHandle(const char *dev)`;
- correções de símbolos globais nos plugins;
- inclusão de headers necessários para `wait`, `fork`, `execl` e XTest.


## 2.2 Correção de símbolos globais e uso de `extern`

O código original continha variáveis globais definidas em headers ou em mais de uma unidade de compilação. Em toolchains atuais isso provocou erros de múltipla definição durante a etapa de linkedição.

A correção adotada foi separar declaração e definição:

- headers passaram a utilizar `extern` quando necessário;
- cada variável global passou a possuir uma única definição efetiva em um arquivo `.c`;
- as referências aos símbolos permaneceram disponíveis para as demais unidades de compilação.

Foram corrigidos, entre outros, os seguintes casos:

- `cfgfile` e `cfgfile_basename` no subsistema da GUI;
- `controllerMap` no plugin `dfinput`;
- `Config conf` no plugin `dfnet`;
- `Settings settings` no plugin `bladesio1`.

Essa abordagem preservou a estrutura original do PCSXR, evitando alterações desnecessárias na arquitetura do projeto.


## 2.3 Dependências e ambiente de compilação

A recuperação do PCSXR exigiu a instalação de bibliotecas de desenvolvimento que não estavam disponíveis inicialmente no sistema.

Entre as dependências necessárias identificadas durante o processo estão:

- GLib 2.x;
- GTK+ 3;
- SDL2;
- XTest;
- XVideo;
- bibliotecas e headers relacionados ao sistema gráfico X11;
- ferramentas de compilação e geração utilizadas pelo Autotools.

No Mageia 10, parte dessas dependências foi instalada através do `urpmi`, incluindo:

- `lib64glib2.0-devel`;
- `lib64gtk+3.0-devel`;
- `lib64sdl2.0-devel`;
- `lib64xtst-devel`;
- `lib64xv-devel`.

A instalação foi realizada com `--no-recommends` para manter o conjunto de dependências mais controlado.

A ausência de algumas interfaces de desenvolvimento foi identificada durante a execução do `configure`, especialmente:

- `gtk+-3.0`;
- `glib-2.0`;
- `sdl2`;
- `XTest.h`;
- `Xv.h`.

Após a instalação das dependências correspondentes, o processo de configuração e compilação pôde prosseguir.


## 2.4 Compilação do projeto

Após a correção do código-fonte e instalação das dependências necessárias, o PCSXR foi compilado utilizando `make -j1`.

A opção `-j1` foi utilizada deliberadamente para manter a saída de compilação sequencial e facilitar a identificação da origem de eventuais erros.

O processo de compilação foi concluído para o núcleo do PCSXR, a interface gráfica e os plugins.

Em uma execução final posterior, o `make -j1` percorreu os componentes do projeto e indicou que os alvos já estavam atualizados, utilizando a mensagem "Nada a ser feito".

Também foram observados avisos relacionados ao processamento dos arquivos de tradução (`po`), incluindo "grep: aviso: \\ perdida antes de #:". Esses avisos não impediram a compilação e não afetaram os binários funcionais do PCSXR.

O executável principal gerado foi `/usr/local/bin/pcsxr`.

A versão reportada pelo executável é `pcsxr 1.9.95`.

A compilação foi realizada preservando a arquitetura original do projeto e utilizando alterações pontuais no código-fonte.


## 2.5 Plugins compilados e auditoria de dependências

A recuperação do PCSXR incluiu a compilação e verificação dos principais plugins do projeto.

Foram gerados os seguintes módulos:

- `libDFInput.so`;
- `libDFSound.so`;
- `libDFXVideo.so`;
- `libDFCdrom.so`;
- `libDFNet.so`;
- `libBladeSio1.so`.

Os arquivos compilados encontram-se nos respectivos diretórios `.libs` da árvore de código-fonte.

Também foram compilados os respectivos programas de configuração:

- `cfgDFInput`;
- `cfgDFSound`;
- `cfgDFXVideo`;
- `cfgDFCdrom`;
- `cfgDFNet`;
- `cfgBladeSio1`.

Como parte da validação, os seis plugins foram submetidos à análise de dependências dinâmicas utilizando `ldd`.

A auditoria não apresentou entradas `not found`, indicando que as bibliotecas dinâmicas necessárias estavam disponíveis no ambiente utilizado para a execução.

Essa verificação foi importante para separar problemas de compilação, problemas de linkedição e problemas de carregamento dos plugins durante a execução do PCSXR.


## 2.5 Plugins compilados e auditoria de dependências

A recuperação do PCSXR incluiu a compilação e verificação dos principais plugins do projeto.

Foram gerados os seguintes módulos:

- `libDFInput.so`;
- `libDFSound.so`;
- `libDFXVideo.so`;
- `libDFCdrom.so`;
- `libDFNet.so`;
- `libBladeSio1.so`.

Os arquivos compilados encontram-se nos respectivos diretórios `.libs` da árvore de código-fonte.

Também foram compilados os respectivos programas de configuração:

- `cfgDFInput`;
- `cfgDFSound`;
- `cfgDFXVideo`;
- `cfgDFCdrom`;
- `cfgDFNet`;
- `cfgBladeSio1`.

Como parte da validação, os seis plugins foram submetidos à análise de dependências dinâmicas utilizando `ldd`.

A auditoria não apresentou entradas `not found`, indicando que as bibliotecas dinâmicas necessárias estavam disponíveis no ambiente utilizado para a execução.

Essa verificação foi importante para separar problemas de compilação, problemas de linkedição e problemas de carregamento dos plugins durante a execução do PCSXR.


## 2.6 Instalação do executável e recursos

A instalação final foi realizada de forma seletiva, evitando uma instalação indiscriminada de todos os componentes do projeto.

Foram instalados:

- o executável `pcsxr`;
- o arquivo `.desktop`;
- o arquivo principal `pcsxr.ui`;
- os recursos gráficos PNG;
- o ícone do aplicativo;
- os arquivos `.ui` utilizados pelos plugins.

Os principais destinos utilizados foram:

- `/usr/local/bin/pcsxr`;
- `/usr/local/share/applications/pcsxr.desktop`;
- `/usr/local/share/pcsxr/`;
- `/usr/local/share/pixmaps/`;
- `/usr/local/share/psemu/`.

A instalação dos componentes correspondentes foi realizada utilizando os alvos específicos do projeto:

- `make -C gui install-exec-am`;
- `make -C data install-data-am`;
- `make -C pixmaps install-data-am`.

Os plugins compartilhados não foram instalados em `/usr/local/lib/games/psemu/`.

Foi mantida a cadeia ativa de plugins em `~/.pcsxr/plugins/`, utilizando links simbólicos para os arquivos `.so` compilados diretamente na árvore do projeto.

Essa configuração permitiu continuar testando os plugins recém-compilados sem duplicar cópias dos módulos no sistema.


## 2.7 Cadeia ativa de plugins

A configuração utilizada durante a validação manteve os plugins ativos em `~/.pcsxr/plugins/`.

Os links simbólicos apontam diretamente para os módulos compilados na árvore do projeto:

- `libBladeSio1.so` → `plugins/bladesio1/.libs/libBladeSio1.so`;
- `libDFCdrom.so` → `plugins/dfcdrom/.libs/libDFCdrom.so`;
- `libDFInput.so` → `plugins/dfinput/.libs/libDFInput.so`;
- `libDFNet.so` → `plugins/dfnet/.libs/libDFNet.so`;
- `libDFSound.so` → `plugins/dfsound/.libs/libDFSound.so`;
- `libDFXVideo.so` → `plugins/dfxvideo/.libs/libDFXVideo.so`.

Essa organização garante que os testes de execução utilizem os mesmos binários produzidos durante a compilação e facilita a repetição dos testes após novas alterações no código-fonte.

A resolução dos links foi verificada com `readlink -f`, confirmando que os seis plugins apontavam para os respectivos arquivos `.so` dentro da árvore de compilação.


## 2.8 BIOS e configuração do PCSXR

Para a execução real do emulador foi utilizado um BIOS válido do PlayStation 1:

- arquivo: `SCPH1001.BIN`;
- tamanho verificado: 512 KiB;
- localização utilizada: `~/.pcsxr/bios/`.

O arquivo foi referenciado pela configuração através de:

`Bios = SCPH1001.BIN`

O diretório de BIOS utilizado pelo PCSXR foi:

`/home/lexluthor/.pcsxr/bios/`

A configuração principal foi armazenada em:

`/home/lexluthor/.pcsxr/pcsxr.cfg`

A configuração final utilizou:

- `libDFXVideo.so` como GPU;
- `libDFSound.so` como SPU;
- `libDFCdrom.so` como CD-ROM;
- `libBladeSio1.so` como SIO1;
- `libDFInput.so` como controle 1;
- `libDFInput.so` como controle 2;
- Netplay desativado.

Também foram configurados os diretórios de BIOS, plugins, imagens ISO e memory cards.

O BIOS utilizado durante os testes não faz parte deste projeto de código-fonte e não deve ser distribuído no repositório GitHub.


## 2.9 Configuração final e limpeza das opções de CPU

Durante a fase de testes, algumas opções relacionadas à CPU do PCSXR foram habilitadas experimentalmente.

Após a avaliação, essas opções foram removidas da configuração final e o arquivo `pcsxr.cfg` foi retornado ao estado-base utilizado para a validação dos jogos.

A configuração final manteve:

- `Cpu = 0`;
- `PsxType = 0`;
- `PsxAuto = 1`;
- `SlowBoot = 0`;
- `Dbg = 0`;
- `PsxOut = 0`;
- `SpuIrq = 0`;
- `RCntFix = 0`;
- `VSyncWA = 0`;
- `NoMemcard = 0`;
- `Widescreen = 0`;
- `HackFix = 0`;
- `RewindCount = 0`;
- `RewindInterval = 0`.

A limpeza foi realizada para evitar que configurações experimentais interferissem nos testes finais.

Foram preservadas cópias de segurança do arquivo de configuração durante o processo, incluindo versões anteriores às alterações e à limpeza das opções de CPU.

O objetivo foi manter uma configuração final simples, reproduzível e sem ajustes experimentais desnecessários.


## 2.10 Controles e memory cards

Durante a validação do PCSXR, o controle USB foi reconhecido pelo plugin `libDFInput.so`.

A configuração utilizada apresentou:

- `1: USB Gamepad`;
- modos disponíveis: Digital, Analog e Mouse;
- controle 1 funcional;
- controle 2 disponível pela mesma configuração do plugin.

Os testes confirmaram funcionamento normal dos comandos durante a execução dos jogos.

Também foram configurados dois arquivos de memory card:

- `~/.pcsxr/memcards/card1.mcd`;
- `~/.pcsxr/memcards/card2.mcd`.

A configuração correspondente foi registrada em `pcsxr.cfg` através dos parâmetros `Mcd1` e `Mcd2`.

Os memory cards fazem parte da configuração local de execução e não são necessários para a distribuição do código-fonte do projeto.


## 2.11 Validação real do PCSXR

Após a conclusão da compilação, instalação, configuração dos plugins e definição do BIOS, o PCSXR foi submetido a testes com jogos reais de PlayStation 1.

Foram utilizados três títulos como referência de validação:

- Crash Team Racing — `SCUS-94426`;
- Winning Eleven 2002 — `SLPM87056`;
- FIFA Soccer 2005 — `SLUS01585`.

Os testes não foram limitados à inicialização do executável. Foram observados os principais componentes da execução:

- inicialização do BIOS;
- carregamento do jogo;
- renderização da imagem;
- reprodução de áudio;
- reconhecimento dos controles;
- resposta durante o gameplay;
- velocidade de execução.

O resultado geral foi considerado funcional para os três títulos utilizados nos testes.


## 2.12 Validação detalhada — Crash Team Racing

O jogo Crash Team Racing (`SCUS-94426`) foi utilizado como teste funcional principal após a conclusão das correções do PCSXR e da limpeza final do plugin DFXVideo.

O teste foi repetido após a implementação definitiva da seleção do formato RGB XVideo AR24.

Durante a execução foram observados:

- imagem apresentada normalmente;
- áudio funcionando normalmente;
- controle USB funcionando;
- comandos respondendo durante o gameplay;
- jogo executando normalmente;
- velocidade de execução considerada normal.

O resultado foi reproduzido com a configuração final do PCSXR, sem necessidade de habilitar opções experimentais de CPU.

Esse teste confirmou que a alteração realizada no DFXVideo não impediu o funcionamento normal do emulador com um jogo real.


## 2.13 Validação adicional — Winning Eleven 2002 e FIFA Soccer 2005

Além do Crash Team Racing, foram realizados testes funcionais com:

- Winning Eleven 2002 (`SLPM87056`);
- FIFA Soccer 2005 (`SLUS01585`).

Os dois títulos foram executados utilizando a mesma infraestrutura final do PCSXR, incluindo:

- BIOS configurado;
- DFXVideo;
- DFSound;
- DFCdrom;
- DFInput;
- BladeSio1;
- configuração de memory cards;
- controle USB.

Os testes confirmaram funcionamento dos jogos dentro da configuração utilizada no projeto.

Esses resultados ampliaram a validação para diferentes títulos, evitando que a conclusão sobre o funcionamento do PCSXR dependesse de apenas um jogo.
