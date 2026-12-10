# Roadmap de telemetria de sistema

## Objetivo

Evoluir o CPU Reader de uma biblioteca de métricas de CPU para uma biblioteca C99 de observabilidade local do Linux. A biblioteca deve ser consumível sem GTK, ncurses, systemd ou serviços externos. Interfaces gráficas e monitores serão clientes da API pública.

Esta roadmap descreve entregas incrementais; não declara métricas planejadas como implementadas. O item 1 da entrega final agrupa as issues #45–#50 e só será encerrado após todos os domínios e gates abaixo estarem implementados e validados.

**Estado atual:** API beta implementada e integrada aos frontends; critérios técnicos das iterações 1–4 cobertos por fixtures. A ADR-0016 foi aceita. O item 1 aguarda apenas a conclusão do último ciclo de validação e merge da PR #57; a API ainda não é ABI estável.

## Princípios de engenharia

1. **Estado explícito:** cada métrica informa OK, baseline, indisponível ou erro. Ausência nunca é codificada como zero.
2. **Snapshot coerente:** cada leitura inclui timestamp monotônico, unidade, origem conhecida e validade; métricas independentes podem falhar sem invalidar o restante do snapshot.
3. **Ownership explícito:** estruturas de saída pertencem ao chamador ou têm funções de init/destroy claras. Sem ponteiros para buffers temporários.
4. **Concorrência documentada:** contextos de amostragem são independentes; compartilhamento entre threads exige sincronização externa, salvo contrato explícito diferente.
5. **Parsing defensivo:** validar linhas truncadas, tokens extras, conversões numéricas, overflow, contadores regressivos e limites de memória.
6. **Testes determinísticos:** usar fixtures e caminhos de fonte configuráveis. Testes do core não dependem de sensores reais, GPU ou GTK.
7. **Compatibilidade aditiva:** preservar a API legada em include/cpu.h. Novas capacidades entram em cabeçalhos dedicados; mudanças incompatíveis exigem versionamento/ADR.
8. **Sem privilégios desnecessários:** leituras comuns devem funcionar como usuário normal; recursos restritos retornam indisponibilidade documentada.

## Arquitetura-alvo

- **API pública:** estruturas de snapshot, enums de estado, unidades e contratos de ownership.
- **Coletores internos:** módulos isolados para CPU, memória/PSI, processos/carga, rede, filesystem e I/O de bloco.
- **Normalização:** parsing e cálculos de delta separados da apresentação.
- **Diagnóstico:** status e origem por métrica; falhas parciais preservam os valores válidos.
- **Consumidores:** CLI, GTK e aplicações de terceiros dependem apenas dos cabeçalhos públicos e da biblioteca.

## Plano incremental

### Iteração 0 — contrato e critérios
Issue: #45

Definir API, estados, timestamp, unidades, ownership, thread-safety e compatibilidade antes de estabilizar símbolos públicos.

Aceite:
- [x] API proposta documentada em [telemetry-api-design.md](telemetry-api-design.md).
- [x] Revisão do contrato e decisão arquitetural registrada na ADR-0016.
- [x] Estruturas determinísticas com arrays fixos limitados e ownership caller-owned documentado.
- [x] Estados e unidades não ambíguos.
- [x] Política de versionamento aditivo e preservação da API legada descritas.

### Iteração 1 — CPU por processador lógico
Issue: #46

Adicionar contexto explícito de amostragem e coleção dinâmica/limitada de CPUs lógicas. IDs de CPU não serão presumidos contíguos. A primeira amostra será baseline, e regressões/overflow invalidarão somente a métrica afetada.

Aceite:
- [x] Fixtures de /proc/stat com IDs esparsos, campos adicionais e CPU hotplug.
- [x] Testes para linha truncada, overflow, baseline e contador regressivo.
- [x] Limites explícitos e sem pressuposto de IDs contíguos.
- [x] API legada agregada permanece compatível.

### Iteração 2 — memória, swap e pressão
Issue: #47

Adicionar MemTotal/MemAvailable e swap a partir de /proc/meminfo; PSI será opcional.

Aceite:
- [x] Percentuais calculados apenas com denominador válido.
- [x] Unidades e escopo host/container documentados.
- [x] PSI ausente não invalida outras métricas.
- [x] Fixtures para MemAvailable, fallback MemFree, dados inválidos e overflow.

### Iteração 3 — carga e processos
Issue: #48

Expor load average, processos runnable e total de processos como conceitos separados.

Aceite:
- [x] Load average 1/5/15 min e contadores runnable/total nomeados como scheduling tasks, sem confundir tarefas com processos.
- [x] Inventário de processos permanece no frontend e não é apresentado como API pública nesta iteração; contagem independente via /proc fica para a API de processos do item 2.
- [x] Fixtures de loadavg válidas e malformadas não dependem do estado do host.

### Iteração 4 — rede e armazenamento
Issue: #49

Separar capacidade do filesystem, contadores de I/O por dispositivo e taxas de rede. Taxas exigem duas amostras monotônicas válidas.

Aceite:
- [x] Contadores absolutos e taxas têm campos distintos.
- [x] Interface/dispositivo removido ou contador reiniciado invalida o delta afetado e reappearance volta a baseline.
- [x] Loopback é controlado por opção e testado.
- [x] Capacidade de filesystem permanece separada de throughput de bloco.

### Iteração transversal — CI e qualidade
Issue: #50

Cada PR deve compilar e executar os testes aplicáveis antes de ser elegível para integração.

Aceite:
- [x] GCC e Clang.
- [x] Testes funcionais, ASan/UBSan, hardening e Cppcheck.
- [x] Core sem dependências de GUI; GTK4 validado como pacote/consumer separado.
- [x] ARM64, ARMv7/QEMU e auditoria Ubuntu/Fedora/Alpine.
- [x] Documentação de unidade, status, origem, ownership e concorrência.

## Definition of Done para cada PR

- Escopo limitado a uma issue/iteração.
- Critérios de aceite marcados com evidências ou logs de CI.
- Testes novos para caminhos de sucesso, falha e limites.
- Sem regressão nos testes existentes e na API legada.
- Documentação atualizada junto com o código.
- Sem declarar teste executado quando ele não foi executado.
- PR permanece draft enquanto compilação e testes não tiverem evidência suficiente.

## Ordem de entrega obrigatória

1. Concluir iterações 0–4 e a integração transversal do item 1.
2. Executar todos os gates de segurança, testes, sanitizers, análise estática e CI; registrar SHA, workflows e logs.
3. Atualizar README, arquitetura, API, suporte, build, validação, changelog e site com o comportamento efetivamente entregue.
4. Abrir PR de entrega do item 1, manter draft enquanto houver falha ou evidência incompleta, corrigir e reexecutar.
5. Mesclar o item 1 somente com gates aprovados. Só então iniciar o item 2 (gerenciamento de processos).

## Fora do primeiro ciclo

GPU, SMART/temperatura de disco, métricas por cgroup, sensores dependentes de drivers específicos e coleta que exija privilégios serão avaliados em issues separadas após a API base. Não serão simulados quando ausentes.
