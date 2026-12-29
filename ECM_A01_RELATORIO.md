# A01 — Relatório técnico de implementação e validação ECM

**Estado:** concluído funcionalmente e validado no ambiente de desenvolvimento.  
**Data do fechamento:** 29/12/2026.  
**Árvore de trabalho:** `pcsxr-ecm-audit-work`, branch `chd-support`.  
**Arquivo principal:** `libpcsxcore/cdriso.c`; estruturas e suporte do decodificador em `libpcsxcore/ecm.h`.

## 1. Objetivo

Implementar leitura de imagens ECM no caminho CDRISO do PCSXR, preservando a compatibilidade com o carregamento existente e evitando que a reprodução normal dependa de manter a imagem inteira decodificada em memória.

A implementação mantém a decodificação integral como etapa de validação e referência. A reprodução passa a consultar o índice de registros ECM e ler somente o intervalo comprimido necessário para reconstruir o setor solicitado.

## 2. Estruturas e estratégia

- `ECMContext` mantém o estado associado ao arquivo físico, incluindo tamanho lógico, contagem de setores, cache de referência e índice.
- `ECMIndexEntry` representa um registro ECM comprimido, com offsets lógico e físico de 64 bits, tamanho de saída, quantidade e tamanhos das unidades e tipo do registro.
- O índice é por registro ECM, não por setor decodificado.
- O cache de referência utiliza blocos de 128 MiB no backend de RAM selecionável; o backend temporário permanece disponível.
- O estado é associado ao arquivo ECM físico e respeita a gestão de referências do contexto.

## 3. Correções e proteções incorporadas

Durante a implementação e auditoria foram tratados os seguintes pontos:

- leitura e validação do cabeçalho e dos registros ECM;
- tratamento dos tipos de registro e reconstrução dos setores;
- alinhamento da leitura em setores Mode 2 raw;
- reconstrução dos bytes de endereço Mode 2 que não são armazenados no fluxo ECM;
- limites para setores negativos, offsets e intervalos fora do tamanho lógico;
- proteção contra leitura de cache incompleto ou índice não validado;
- dimensionamento e consulta do índice com offsets de 64 bits;
- leitura de intervalos que atravessam unidades/registros, quando aplicável;
- limpeza dos recursos do contexto e do cache nos caminhos de encerramento/erro;
- preservação do contrato de retorno de 2352 bytes por setor no caminho CDRISO.

As verificações de limites são feitas antes do cálculo/uso do offset de leitura. O setor é relativo ao `base` em bytes; o offset final é calculado em 64 bits.

## 4. Fluxo de validação e reprodução

1. O arquivo ECM é analisado e seu índice é construído.
2. A decodificação integral percorre o fluxo e valida o conteúdo/checksum antes de liberar o caminho normal de reprodução.
3. O resultado decodificado permanece disponível no cache de referência para comparação.
4. Na reprodução normal, `cdread_ecm_decode_ctx()` consulta o índice e `ecm_index_read_range()` lê/reconstrói apenas o intervalo solicitado.
5. A leitura normal verifica se o setor está dentro do tamanho lógico e retorna `CD_FRAMESIZE_RAW` (2352) em caso de sucesso.

A alteração final de 29/12/2026 substituiu a leitura de setor a partir do cache de referência pela leitura indexada da fonte ECM. A validação integral/checksum continua sendo pré-condição; portanto, o índice não é usado como atalho para ignorar a validação do arquivo.

## 5. Testes executados

- Comparação entre leituras indexadas e os setores correspondentes do cache decodificado.
- Verificação de dois arquivos ECM de aproximadamente 307.187.664 e 474.431.328 bytes.
- 128 leituras aleatórias por arquivo na validação comparativa.
- Compilação do núcleo após a integração da leitura indexada.
- Compilação completa do projeto com `make -j2`, incluindo a linkagem de `gui/pcsxr`.
- Execução do emulador e teste prático pelo usuário: funcionamento confirmado, sem problemas observados.

**Resultado:** aprovado nos testes realizados no ambiente Mageia 10 x86_64 utilizado no desenvolvimento.

## 6. Alteração final registrada

No diff final de `libpcsxcore/cdriso.c`:

- foi declarado `ecm_index_read_range()`;
- a leitura normal exige contexto validado, destino válido e setor dentro dos limites;
- o offset é calculado como `base + sector * CD_FRAMESIZE_RAW` em `uint64_t`;
- a leitura indexada substitui a chamada a `ecm_cache_read_sector()` no caminho normal;
- o retorno de sucesso continua sendo `CD_FRAMESIZE_RAW`.

O cache decodificado permanece como referência de validação, não como fonte da leitura normal após a mudança.

## 7. Escopo e limitações do resultado

Este fechamento confirma o funcionamento nos arquivos e no ambiente efetivamente testados. Não equivale a uma matriz de testes em todas as distribuições, arquiteturas ou imagens ECM possíveis.

A etapa A05 do roteiro geral continua responsável pelos testes de regressão integrados das implementações do projeto. Não se deve reabrir a auditoria CHD já concluída anteriormente apenas por causa deste fechamento ECM.

## 8. Estado

**A01 — ECM: CONCLUÍDO E TESTADO.**

A integração desta versão ao repositório original `pcsxr-original` ainda é uma atividade separada. Deve ocorrer com backup, comparação de bases e revisão do diff, sem sobrescrever alterações preexistentes.


---

**Nota de integração:** relatório histórico da árvore de auditoria, preservado no repositório principal. A referência à integração pendente descreve o estado no fechamento da auditoria, não o estado atual. Os arquivos `libpcsxcore/ecm.h` e `libpcsxcore/cdriso.c` foram comparados entre os repositórios publicados; o primeiro é idêntico e o segundo contém uma declaração adicional no principal.
