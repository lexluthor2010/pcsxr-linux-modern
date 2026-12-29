# Roteiro oficial de desenvolvimento — PCSXR

Este documento registra a sequência de trabalho acordada para a evolução do PCSXR. Os estados refletem o planejamento em 29/12/2026; itens futuros não devem ser considerados implementados ou validados.

## A01 — Suporte funcional a ECM

**CONCLUÍDO E TESTADO**

Implementação do suporte ECM no CDRISO, incluindo índice por registros, validação integral/checksum, leitura indexada sob demanda, verificações de limites e testes comparativos/práticos.

Relatório: [ECM_A01_RELATORIO.md](ECM_A01_RELATORIO.md).

## A02 — Suporte a playlists .m3u

**PENDENTE**

Implementar suporte a playlists `.m3u` para ECM, CHD e demais formatos compatíveis, mantendo também o carregamento individual já existente.

Escopo:
- abrir e selecionar jogos/discos listados na playlist;
- suportar jogos multidisco com PBP e múltiplos arquivos CHD;
- preservar o carregamento direto de arquivos individuais;
- integrar a seleção/troca de discos ao mecanismo existente, sem regressões.

## A03 — Melhorias de desempenho PCSX-ReARMed

**PENDENTE**

Investigar e implementar melhorias de desempenho provenientes do PCSX-ReARMed, avaliando cuidadosamente compatibilidade com a arquitetura atual do PCSXR e sem introduzir regressões.

## A04 — CHD GD-ROM com dois discos PS1 em um único arquivo

**PENDENTE — INVESTIGAÇÃO DE VIABILIDADE**

Investigar se a estrutura CHD e o mecanismo de troca de discos já existente permitem representar/acessar dois discos de PlayStation dentro de um único arquivo. Implementar somente se a estrutura e os metadados permitirem uma solução correta e sustentável.

A auditoria geral de CHD já foi realizada anteriormente e não deve ser repetida sem uma nova evidência concreta ou um defeito reproduzível. A04 é uma investigação específica de viabilidade GD-ROM/multidisco, não uma reabertura da auditoria CHD concluída.

## A05 — Testes integrados e regressões

**PENDENTE**

Após A02, A03 e A04, testar as três implementações em conjunto e verificar regressões nos fluxos existentes. Registrar arquivos, cenários, resultados e limitações observadas.

## A07 — Auditoria e validação de .BIN

**PENDENTE — ESCOPO A DEFINIR**

Realizar auditoria específica do tratamento de arquivos `.BIN`, definindo casos de teste e critérios de validação antes de qualquer alteração.

## Regras de execução

- Consultar os relatórios anteriores antes de iniciar auditorias ou alterações, para evitar repetir trabalho já concluído.
- Registrar também investigações negativas e caminhos descartados.
- Antes de editar, criar backup e identificar o estado do repositório.
- Fazer alterações pequenas e verificáveis; usar asserções nos scripts de edição quando aplicável.
- Executar `git diff --check` e compilar após cada grupo coerente de correções.
- Manter comentários próximos às alterações explicando comportamento esperado, motivo e invariantes relevantes.
- Não transferir alterações para `pcsxr-original` sem comparar bases, verificar o estado do worktree e preservar alterações existentes.
