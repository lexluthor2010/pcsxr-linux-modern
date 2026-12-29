# Relatório Técnico — PCSXR Linux Modern

## 1. Objetivo

Recuperação do PCSXR 1.9.95 para compilação e execução em um ambiente Linux moderno, documentando as correções necessárias e a validação realizada.

## 2. Ambiente de validação

- Notebook: Semp Toshiba STI IS 1412
- Placa-mãe: R40IIx Rev. 0.2 — P/N 37GR40000-20
- CPU: Intel Pentium Dual-Core T4300 @ 2.10 GHz
- GPU: Intel GL40 / GMA 4500M
- Sistema: Mageia 10 x86_64
- Kernel: 6.18.x
- PCSXR: 1.9.95

## 3. Problemas encontrados

O código original foi desenvolvido para um ambiente Linux consideravelmente mais antigo. Durante a compilação foram encontrados problemas relacionados principalmente a:

- declarações de funções incompatíveis com suas chamadas;
- símbolos globais definidos em múltiplos módulos;
- interfaces antigas entre GUI, núcleo e plugins;
- dependências e headers X11 atuais;
- diferenças de compiladores e regras modernas de linkedição;
- seleção de formato RGB no plugin DFXVideo.

## 4. Correções realizadas

### GUI e núcleo

- Correção da interface de `LoadConfig()`.
- Ajustes nas declarações e chamadas relacionadas à configuração.
- Correção de declarações utilizadas pela janela About.
- Correções nas interfaces de atualização de plugins e BIOS.

### Símbolos globais

Variáveis que anteriormente eram definidas diretamente em headers ou em mais de um módulo foram reorganizadas utilizando `extern` e uma única definição efetiva.

Foram corrigidos, entre outros:

- `cfgfile`
- `cfgfile_basename`
- `controllerMap`
- estruturas de configuração do DFNet
- `Settings` do BladeSio1

### Plugins

Foram realizadas correções nos plugins:

- DFInput
- DFSound
- DFXVideo
- DFCdrom
- DFNet
- BladeSio1

Também foram ajustados headers e chamadas relacionadas a X11, processos e espera de processos.

### DFCdrom

A declaração de:

`OpenCdHandle()`

foi atualizada para receber explicitamente o dispositivo utilizado.

### CDRISO

Foi corrigida a interface de `handlearchive()` e renomeada a função local `uncompress2` para evitar conflito de símbolos.

## 5. Correção DFXVideo — RGB AR24

Durante os testes do DFXVideo foi observado:

`RGB mode found. id: ffffffff, depth: 32`

seguido de:

`Warning: Depth does not match screen depth (24)`

e posteriormente:

`Acceptable RGB mode not found. Using YUV.`

O problema ocorria porque o código antigo comparava a profundidade do formato Xv com a profundidade padrão do X11.

Em determinadas configurações, o formato RGB AR24 possui 32 bits por pixel enquanto a tela utiliza profundidade 24.

A correção passou a selecionar explicitamente um formato RGB de 32 bits quando disponível, utilizando YUV somente como fallback.

O patch está disponível em:

`pcsxr-dfxvideo-rgb-ar24.patch`

A documentação detalhada está em:

`DFXVIDEO_RGB_AR24_FIX.md`

## 6. Compilação

A versão final foi compilada utilizando:

`make -j1`

e instalada em:

`/usr/local/bin/pcsxr`

A execução de:

`pcsxr --help`

confirmou:

`pcsxr 1.9.95`

## 7. Verificação dos plugins

Foram verificadas as dependências dinâmicas dos principais plugins utilizados pelo PCSXR.

Não foram encontrados erros de bibliotecas compartilhadas ausentes (`not found`) nos plugins validados.

## 8. Testes práticos

A versão compilada foi testada com diferentes jogos de PlayStation:

- Crash Team Racing — SCUS-94426
- Winning Eleven 2002 — SLPM87056
- FIFA Soccer 2005 — SLUS01585

Foram observados:

- inicialização;
- imagem;
- áudio;
- controles;
- execução em velocidade normal;
- funcionamento durante o jogo.

Os testes confirmaram funcionamento dentro da configuração utilizada no projeto.

## 9. BIOS e conteúdo protegido

A BIOS utilizada durante os testes pertence ao ambiente local e não faz parte deste repositório.

BIOS, imagens de jogos, cartões de memória e outros conteúdos protegidos por direitos autorais não devem ser distribuídos junto com o projeto.

## 10. Reprodução em outros sistemas

As correções foram validadas no ambiente descrito neste relatório.

Isso não significa que o código esteja automaticamente preparado para qualquer distribuição Linux.

Mudanças de:

- distribuição;
- compilador;
- arquitetura;
- bibliotecas;
- servidor gráfico;
- versões das APIs

podem exigir novas adaptações.

O objetivo é fornecer uma base documentada e reproduzível para a recuperação do PCSXR em sistemas Linux modernos.

## 11. Uso de inteligência artificial

A inteligência artificial foi utilizada como ferramenta de apoio durante a recuperação.

Entre as tarefas auxiliadas estiveram:

- interpretação de mensagens do compilador;
- localização de declarações e referências;
- comparação entre protótipos e chamadas;
- identificação de possíveis conflitos de símbolos;
- elaboração de correções pontuais;
- organização da documentação.

A validação não foi baseada apenas na análise do código.

As alterações foram compiladas e testadas no hardware real, incluindo execução do PCSXR e testes práticos de jogos.

Portanto, o processo demonstra uma possibilidade de utilização de IA como ferramenta auxiliar na recuperação de software legado, mantendo a validação técnica como etapa indispensável.

## 12. Arquivos principais da documentação

- `README.md`
- `RELATORIO_TECNICO.md`
- `pcsxr-final-source.diff`
- `pcsxr-dfxvideo-rgb-ar24.patch`
- `DFXVIDEO_RGB_AR24_FIX.md`

## 13. Conclusão

O PCSXR 1.9.95 foi recuperado, compilado e validado em um sistema Linux moderno.

As alterações foram concentradas em problemas de compatibilidade identificados durante a compilação, linkedição e execução, preservando a estrutura original do projeto sempre que possível.

Este repositório registra as alterações realizadas e serve como referência para trabalhos futuros de recuperação de software Linux legado.


## 14. Implementação ECM — A01 (29/12/2026)

O suporte ECM foi implementado no caminho CDRISO e validado na árvore de desenvolvimento. O relatório específico `ECM_A01_RELATORIO.md` registra arquitetura, correções, limites, fluxo de validação, testes e estado da implementação.

Resumo técnico:

- índice por registro ECM com offsets lógico e físico de 64 bits;
- contexto por arquivo físico e cache decodificado de referência;
- validação integral/checksum antes da reprodução normal;
- leitura indexada sob demanda por setor, usando `ecm_index_read_range()`;
- verificações de limites para setor, base e tamanho lógico;
- manutenção do contrato de leitura de 2352 bytes por setor;
- comparação com cache, 128 leituras aleatórias em cada um de dois arquivos ECM, compilação do projeto e teste prático do emulador.

**Resultado A01:** concluído funcionalmente e testado no ambiente Mageia 10 x86_64 utilizado no desenvolvimento. A integração ao repositório original é uma etapa posterior e separada. A etapa A05 ainda cobre regressões integradas do conjunto do projeto.
