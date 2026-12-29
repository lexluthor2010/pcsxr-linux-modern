# PCSXR 1.9.95 — Linux Modern Recovery

## Sobre o projeto

Projeto de recuperação, modernização e manutenção do PCSXR 1.9.95 para sistemas Linux atuais.

O trabalho busca preservar o funcionamento do emulador, corrigir incompatibilidades do código legado com compiladores e bibliotecas modernas, recuperar a compilação dos componentes e ampliar a compatibilidade com imagens de CD-ROM de jogos de PlayStation.

O projeto mantém a arquitetura original do PCSXR, incluindo núcleo, interface gráfica e sistema de plugins.

## Estado atual

- Código-base PCSXR 1.9.95 recuperado e compilável.
- Interface gráfica e plugins principais compilados.
- Suporte nativo a imagens CHD integrado ao núcleo.
- Leitura de imagens ECM integrada e testada.
- Leitores de formatos de CD-ROM mantidos e aprimorados.
- Correção de compatibilidade do modo RGB AR24 no plugin DFXVideo.
- Sistema de compilação e distribuição Linux em manutenção.
- Suporte a playlists multidisco e outras melhorias ainda em desenvolvimento.

## Recuperação e modernização

A recuperação envolveu correções em diferentes partes do projeto:

- Compatibilidade entre protótipos, declarações e implementações.
- Correção de símbolos globais duplicados e declarações `extern`.
- Ajustes em estruturas e chamadas incompatíveis com toolchains atuais.
- Atualização de dependências, cabeçalhos e regras de compilação.
- Recuperação da compilação dos plugins.
- Correções no processo de instalação e empacotamento.
- Integração de bibliotecas necessárias à leitura de imagens de disco.

Entre as correções específicas do núcleo e dos plugins estão:

- Ajustes na interface de `LoadConfig()` e nas declarações relacionadas à configuração e à janela About.
- Correções nas interfaces de atualização de plugins e BIOS.
- Reorganização de símbolos globais com `extern` e uma única definição efetiva, incluindo `cfgfile`, `cfgfile_basename`, `controllerMap`, estruturas de configuração do DFNet e `Settings` do BladeSio1.
- Atualização da declaração de `OpenCdHandle()` para receber explicitamente o dispositivo utilizado pelo DFCdrom.
- Correção da interface de `handlearchive()` e renomeação da função local `uncompress2` para evitar conflito de símbolos.
- Ajustes de headers e chamadas relacionados a X11, processos e espera de processos.

## Componentes e plugins

O PCSXR utiliza uma arquitetura baseada em plugins:

| Componente | Responsabilidade |
|---|---|
| DFInput | Entrada e controles |
| DFSound | Áudio |
| DFXVideo | Vídeo e renderização |
| DFCdrom | Interface de CD-ROM |
| DFNet | Rede |
| BladeSio1 | Comunicação serial |

O núcleo do emulador coordena a execução e a comunicação com esses componentes. As dependências dinâmicas dos principais plugins utilizados foram verificadas; nos plugins validados, não foram encontrados erros de bibliotecas compartilhadas ausentes.

## Correção de vídeo — DFXVideo RGB AR24

Foi corrigida a seleção do modo RGB AR24 no plugin DFXVideo, no arquivo `plugins/dfxvideo/draw.c`.

O diagnóstico identificou que o XVideo disponibilizava o formato AR24 em 32 bits por pixel, enquanto o X11 reportava profundidade padrão 24. A verificação antiga comparava esses valores e descartava o RGB quando eram diferentes, mesmo nessa configuração funcional.

A correção ajustou a identificação do formato RGB (`rgb_id`) e removeu a rejeição baseada exclusivamente na diferença entre `xv_depth` e `DefaultDepth`. A seleção da porta RGB foi preservada; o restante do fluxo de criação da imagem Xv não foi alterado.

**Validação:** após recompilação do plugin, o PCSXR selecionou o formato AR24 e deixou de apresentar o fallback para YUV. Crash Team Racing (SCUS-94426) foi executado com imagem, áudio, controles e velocidade normais no ambiente Mageia 10 testado.

O patch reproduzível está disponível em `pcsxr-dfxvideo-rgb-ar24.patch`. A correção não representa garantia de compatibilidade com todas as combinações de hardware, drivers e servidores gráficos.

## Suporte a imagens de CD-ROM

A maior parte do tratamento de imagens de disco está concentrada em `libpcsxcore/cdriso.c`.

O leitor identifica o formato da imagem e encaminha a abertura para o respectivo parser ou mecanismo de leitura. A implementação contempla diferentes estruturas de disco, trilhas, setores, pregaps, subcanais e dados de áudio.

### Formatos contemplados

| Formato | Situação no projeto |
|---|---|
| CUE/BIN | Leitura por descritores CUE e arquivos de imagem associados. |
| TOC | Leitura de descritores TOC. |
| CCD/IMG | Leitura de descritores CloneCD e imagem associada. |
| MDS/MDF | Leitura de descritores Media Descriptor e imagem associada. |
| CHD | Suporte nativo integrado por meio da biblioteca libchdr. |
| ECM | Decodificação integrada ao leitor de imagens. |
| PBP | Leitura de imagens no formato PBP. |
| CBIN/CBN | Leitura do formato compactado CBIN. |
| ISO e imagens raw | Caminho de leitura de imagens sem descritor, conforme a estrutura reconhecida pelo leitor. |

A presença de um leitor no código não significa que todas as variantes existentes daquele formato tenham sido validadas. A compatibilidade deve ser considerada conforme os testes efetivamente realizados.

### CHD

O suporte CHD foi integrado diretamente ao núcleo, utilizando a biblioteca libchdr incorporada ao projeto.

A implementação contempla:

- Identificação de imagens CHD pela assinatura do formato.
- Leitura dos metadados de trilhas.
- Mapeamento de setores armazenados e regiões virtuais de pregap e postgap.
- Tratamento dos tipos de setor e dos dados associados às trilhas.
- Leitura de dados de subcanal, quando disponíveis.
- Tratamento de estruturas de CD e de metadados relacionados a GD-ROM.

A implementação CHD já passou por auditorias e testes de integração. A investigação de cenários adicionais de GD-ROM permanece no planejamento; isso não significa que a auditoria CHD já concluída precise ser repetida.

### ECM

O suporte ECM foi integrado ao leitor de imagens, permitindo abrir imagens compactadas nesse formato.

A implementação utiliza contextos independentes por arquivo, decodificação dos setores e mecanismos de leitura em blocos. Também contempla cache em memória e caminho alternativo com arquivo temporário.

A opção `--enable-ecm-full` habilita o cache completo em memória, com limite configurado de 128 MiB. Essa opção é desabilitada por padrão.

**Validação funcional:** duas imagens `.bin.ecm` foram abertas diretamente pelo emulador após a integração do código ECM.

### PBP e multidisco

O leitor PBP está presente no núcleo. Entretanto, o gerenciamento de playlists e a seleção organizada de múltiplos discos ainda fazem parte do trabalho pendente.

A implementação planejada deverá permitir o uso de arquivos M3U com imagens ECM, CHD e outros formatos, preservando também a abertura individual de imagens.

### Subcanais e informações auxiliares

O leitor contempla dados auxiliares associados a imagens de CD, incluindo arquivos `.sub` e informações SBI (`.sbi`), conforme o formato e a estrutura da imagem.

O tratamento de subcanais também é integrado à leitura CHD quando os dados correspondentes estão disponíveis.

### Imagens compactadas em arquivos de arquivo

O código contém um caminho opcional de leitura de arquivos compactados por meio da biblioteca libarchive.

Quando habilitado, esse caminho procura entradas regulares no arquivo, seleciona a maior entrada e extrai seu conteúdo para um buffer utilizado pelo leitor.

**Limitação da compilação validada:** a verificação de configuração no Mageia 10 não encontrou a biblioteca libarchive (`-larchive`). Portanto, `HAVE_LIBARCHIVE` não foi definido e esse recurso não está habilitado no binário validado. Não se deve considerar ZIP, 7z ou outros formatos de arquivo como funcionalidade testada nessa compilação.

## Compilação

O projeto utiliza Autotools. Na raiz do repositório, a compilação padrão é realizada com:

    ./autogen.sh
    ./configure
    make -j2

Para habilitar o cache completo de imagens ECM em memória:

    ./configure --enable-ecm-full
    make -j2

A opção `--enable-ecm-full` é opcional e está desabilitada por padrão.

A instalação dos componentes compilados pode ser realizada com:

    sudo make install

As dependências de desenvolvimento necessárias ao núcleo, à interface gráfica e aos plugins devem estar disponíveis no sistema. Recursos opcionais dependem das bibliotecas encontradas durante a configuração.

## Testes e validação

A plataforma de referência para validação é Mageia 10 x86_64.

Os testes funcionais realizados incluem:

- Inicialização de jogos de PlayStation.
- Verificação de imagem e renderização.
- Verificação de áudio.
- Verificação de controles.
- Verificação de velocidade e execução durante o jogo.
- Abertura direta de imagens ECM.
- Testes de integração do suporte CHD.

Entre os jogos utilizados nos testes funcionais estão:

| Jogo | Identificação |
|---|---|
| Crash Team Racing | SCUS-94426 |
| Winning Eleven 2002 | SLPM87056 |
| FIFA Soccer 2005 | SLUS01585 |

Os testes realizados não representam certificação de compatibilidade de todos os jogos ou de todas as variantes dos formatos de imagem.

Arquivos de BIOS, jogos, cartões de memória e outros dados protegidos por direitos autorais não fazem parte da distribuição do projeto.
## Roadmap

As próximas etapas de desenvolvimento estão organizadas na seguinte ordem:

| Etapa | Objetivo | Situação |
|---|---|---|
| A01 | Concluir o suporte ECM mínimo funcional, incluindo testes. | Concluída |
| A02 | Implementar playlists M3U para ECM, CHD e outros formatos, incluindo seleção de jogos e discos, suporte multidisco PBP e múltiplos CHDs, sem remover a abertura individual. | Pendente |
| A03 | Investigar e implementar melhorias de desempenho do PCSX-ReARMed. | Pendente |
| A04 | Investigar suporte a dois discos de PlayStation em um único CHD, utilizando o mecanismo existente de troca de discos quando a estrutura permitir. | Pendente |
| A05 | Testar as três implementações novas e executar testes de regressão. | Pendente |
| A07 | Auditar e validar o tratamento de arquivos `.BIN`. | Pendente |

A numeração corresponde ao roteiro de desenvolvimento do projeto; não representa uma lista de versões ou releases.

## Bibliotecas incorporadas e licenças

A biblioteca libchdr está incorporada ao código do projeto, juntamente com seus arquivos de licença e dependências distribuídas em seu diretório.

Os arquivos de licença do projeto e das bibliotecas de terceiros devem ser preservados nas distribuições e nos pacotes gerados.

Consulte `COPYING` e os arquivos de licença presentes nos diretórios das dependências para conhecer os termos aplicáveis a cada componente.

## Distribuição

O sistema de compilação inclui regras para preparar a distribuição do código-fonte e seus componentes necessários.

A distribuição deve preservar:

- Código-fonte do PCSXR e dos plugins.
- Arquivos necessários à compilação.
- Biblioteca libchdr e dependências incorporadas.
- Arquivos de licença e avisos de terceiros.
- Recursos gráficos e arquivos utilizados pela interface.

A geração de um pacote de distribuição não significa que todas as dependências opcionais estejam disponíveis no sistema de destino. Cada ambiente deve ser configurado e validado conforme suas bibliotecas instaladas.
