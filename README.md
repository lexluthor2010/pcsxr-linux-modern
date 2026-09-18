# PCSXR 1.9.95 — Linux Modern Recovery

Projeto de recuperação, atualização e validação do **PCSXR 1.9.95** para sistemas Linux modernos.

O objetivo foi recuperar um código legado originalmente desenvolvido para ambientes Linux antigos, corrigir problemas de compilação e compatibilidade encontrados em toolchains atuais e validar o resultado em hardware real.

## Plataforma de validação

- Notebook: Semp Toshiba STI IS 1412
- Placa-mãe: R40IIx Rev. 0.2 — P/N 37GR40000-20
- CPU: Intel Pentium Dual-Core T4300 @ 2.10 GHz
- GPU: Intel Mobile 4 Series / GL40 / GMA 4500M
- Sistema: Mageia 10 x86_64
- PCSXR: 1.9.95

A validação foi realizada no hardware físico acima. Outras distribuições ou configurações podem exigir adaptações adicionais.

## O que foi corrigido

O código original apresentava problemas comuns em projetos C antigos compilados com toolchains modernos, incluindo:

- protótipos de funções incompatíveis;
- chamadas de funções sem os argumentos esperados;
- símbolos globais definidos em múltiplos arquivos;
- declarações `extern` ausentes;
- conflitos entre declarações e definições;
- dependências e headers necessários ao ambiente atual;
- problemas em plugins durante a compilação;
- incompatibilidade no tratamento de determinados formatos RGB no DFXVideo.

As correções foram aplicadas diretamente ao código-fonte e documentadas no relatório técnico.

## Correção DFXVideo — RGB AR24

Um dos problemas encontrados estava no tratamento dos formatos XVideo RGB.

Em determinadas configurações, o servidor X apresentava o formato **AR24** com 32 bits por pixel e profundidade de 32 bits, enquanto o `DefaultDepth` do X11 era 24.

O código antigo rejeitava o formato quando a profundidade anunciada pelo formato XVideo não coincidia com a profundidade padrão do X11. Como consequência, o DFXVideo descartava o modo RGB e utilizava YUV como fallback.

A correção permite selecionar corretamente o formato RGB de 32 bpp quando disponível, evitando a rejeição indevida causada pela comparação de profundidade.

Documentação:

- `DFXVIDEO_RGB_AR24_FIX.md`
- `pcsxr-dfxvideo-rgb-ar24.patch`

## Compilação

A árvore foi compilada com Autotools utilizando:

```text
./configure
make -j1
```

O executável final foi instalado em:

```text
/usr/local/bin/pcsxr
```

A versão foi confirmada como:

```text
pcsxr 1.9.95
```

A compilação foi realizada com `make -j1` para manter o processo estável no hardware utilizado na validação.

## Plugins

Foram compilados e verificados:

- DFInput
- DFSound
- DFXVideo
- DFCdrom
- DFNet
- BladeSio1

Os plugins foram auditados com `ldd` e não foram encontrados binários com dependências compartilhadas ausentes.

## Validação prática

O PCSXR foi executado em hardware real e testado com diferentes jogos de PlayStation.

### Crash Team Racing

`SCUS-94426`

### Winning Eleven 2002

`SLPM87056`

### FIFA Soccer 2005

`SLUS01585`

Os testes verificaram:

- inicialização;
- vídeo;
- áudio;
- controles;
- execução do jogo;
- velocidade normal;
- estabilidade durante a utilização.

Os resultados confirmaram o funcionamento do PCSXR dentro da configuração utilizada no projeto.

## BIOS, ISOs e arquivos pessoais

Este repositório **não distribui BIOS de PlayStation, ISOs de jogos ou arquivos pessoais do usuário**.

Cada usuário deve fornecer seus próprios arquivos de BIOS, jogos e cartões de memória de acordo com a legislação aplicável.

## Reprodução em outros sistemas

O projeto foi validado no Mageia 10 x86_64. As correções são direcionadas principalmente a problemas de código e compatibilidade encontrados em ambientes Linux modernos.

Outras distribuições podem utilizar versões ou nomes de pacotes diferentes, além de versões diferentes de GCC, GTK e bibliotecas X11/XVideo. Por isso, uma compilação em outro sistema pode exigir ajustes específicos.

## Documentação

Os principais documentos deste repositório são:

- `RELATORIO_TECNICO.md` — relatório completo do processo de recuperação, correções, compilação e validação.
- `DFXVIDEO_RGB_AR24_FIX.md` — documentação da correção RGB AR24.
- `pcsxr-dfxvideo-rgb-ar24.patch` — patch isolado da correção do DFXVideo.

## Uso de inteligência artificial

A inteligência artificial foi utilizada como ferramenta de apoio durante o processo de recuperação, auxiliando na interpretação de erros de compilação, localização de declarações e referências, comparação de protótipos e chamadas, identificação de conflitos de símbolos, análise de dependências, sugestão de correções e organização da documentação.

As alterações foram compiladas e verificadas no hardware real utilizado no projeto.

A IA foi utilizada como ferramenta de análise e apoio técnico, e não como substituta da validação prática.

## Resultado

O resultado deste trabalho é uma árvore do **PCSXR 1.9.95 recuperada e compilável em um ambiente Linux moderno**, com correções documentadas e validação prática em hardware real.

O projeto demonstra que código legado pode continuar sendo recuperado e utilizado quando problemas de compatibilidade são identificados, corrigidos e devidamente testados.

---

**Licença:** GPL-3.0

**Projeto:** PCSXR 1.9.95 — Linux Modern Recovery
