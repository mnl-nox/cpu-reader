# Referências de engenharia e comparação Open Source

Este documento registra padrões observáveis em projetos Open Source comparáveis. A intenção é aprender com interfaces, contratos e práticas de engenharia; não copiar código, identidade visual ou documentação. Cada implementação deve respeitar a licença e os avisos de copyright do projeto de origem.

## Escopo do CPU Reader

CPU Reader é um projeto Linux/C99 com três produtos relacionados, mas distintos:

1. **Biblioteca libcpu:** API C de informações e telemetria de CPU, sem dependência de UI.
2. **Frontends:** monitores ncurses e GTK4 que consomem métricas do sistema.
3. **Ferramentas de engenharia:** testes, benchmarks, documentação, empacotamento e CI.

O monitor examples/htop.c consome a API pública de telemetria para CPU lógica, memória, swap, PSI, load average, rede e I/O de bloco. Ele ainda lê /proc diretamente para o inventário e os campos específicos de cada processo; a API pública de processos é o item 2 do roadmap.

## Projetos de referência

| Projeto | Linguagem / interface | Padrão relevante | O que adotamos como princípio |
|---|---|---|---|
| [htop](https://github.com/htop-dev/htop) | C, ncurses | Inventário interativo, ordenação, busca, árvore e ações sobre processos | Teclas previsíveis, tabela eficiente, dados de sistema junto ao inventário e dependências opcionais |
| [Glances](https://github.com/nicolargo/glances) | Python, curses e Web | Layout adaptável, modo cliente/servidor e exportação | Separar coleta de apresentação; manter a UI adaptável; tratar exposição remota como superfície de ataque adicional |
| [btop](https://github.com/aristocratos/btop) | C++ e terminal | Painéis, gráficos e telemetria visual | Hierarquia visual, histórico e apresentação compacta; não é referência para compatibilidade C99 |
| [procps-ng](https://gitlab.com/procps-ng/procps) | C, ferramentas Linux | Semântica consolidada de processos e utilitários como ps, top, free e vmstat | Preferir semântica documentada do kernel e evitar inventar unidades ou interpretações |
| [Linux man-pages](https://git.kernel.org/pub/scm/docs/man-pages/man-pages.git) | Documentação de interfaces Linux | Contratos de /proc, procfs, sysfs e chamadas de sistema | Usar documentação do kernel como fonte primária de semântica |

### Lições de htop

- O processo é identificado por PID, mas PID sozinho não identifica uma instância ao longo do tempo: o kernel pode reutilizá-lo.
- Contadores são acumulativos; taxas e percentuais precisam de duas amostras e de um intervalo válido.
- A árvore de processos exige tratar pais ausentes, processos que terminam durante a coleta e ciclos/inconsistências observadas.
- Ações como SIGTERM, SIGKILL, nice e afinidade precisam de confirmação, validação de permissões e mensagens de erro.
- O terminal é uma saída interpretável: nomes e argumentos de processos não podem ser enviados sem sanitização de caracteres de controle.

### Lições de Glances

- A interface deve adaptar a quantidade de informação à área disponível.
- Exportação, API HTTP e modo cliente/servidor são capacidades separadas do monitor local.
- Uma interface remota introduz autenticação, autorização, transporte, exposição de portas e novos riscos. Não deve ser habilitada implicitamente.

### Lições de procps-ng e interfaces do kernel

- /proc/<pid>/stat contém campos posicionais e o campo comm pode conter espaços e parênteses. O parser deve localizar corretamente o delimitador final do nome antes de interpretar os campos seguintes.
- /proc/stat e /proc/<pid>/stat fornecem contadores, não percentuais prontos.
- /proc/meminfo distingue MemFree de MemAvailable; para estimar memória disponível ao workload, MemAvailable é a métrica mais adequada.
- /proc/net/dev e /proc/diskstats fornecem contadores. Taxas precisam de deltas monotônicos, unidades explícitas e tratamento de reset/removal.
- A visibilidade em containers, namespaces e ambientes restritos pode diferir da visão do host.

## Contratos de implementação

### Amostragem

- Usar relógio monotônico para medir intervalos.
- Distinguir baseline, amostra válida, indisponibilidade e erro.
- Rejeitar regressões de contador e overflow.
- Não transformar campo ausente em zero.
- Identificar a instância de processo com PID + starttime, não apenas PID.
- Documentar se CPU% é normalizado para 1 CPU ou para a capacidade total do host.

### Parsing e segurança de terminal

- Validar conversões, limites, linhas truncadas e campos obrigatórios.
- Não confiar em conteúdo de /proc/<pid>/cmdline como texto seguro para terminal.
- Substituir caracteres C0/C1 e ESC por espaços ou marcadores antes de renderizar.
- Usar APIs de impressão com largura limitada; nunca interpolar conteúdo externo como formato printf.
- Não elevar privilégios para obter visibilidade adicional por padrão.

### API e ownership

- Coletores não devem depender de ncurses ou GTK.
- Snapshots devem ter ownership e ciclo de vida documentados.
- Falhas parciais devem preservar métricas válidas de outros subsistemas.
- A API pública deve evoluir aditivamente; alterações incompatíveis exigem ADR e política de versão.
- A UI deve consumir a API pública de telemetria; os contratos beta permanecem versionados e documentados até a estabilização da ABI.

## Dívida técnica e sequência recomendada

1. **Concluído no item 1:** API pública beta para CPU por processador lógico, frequência por CPU quando exposta, temperatura CPU/package, RAM, swap, PSI, load average, rede RX/TX e I/O de bloco. Inclui snapshots, estados, timestamps monotônicos, fixtures e integração aos monitores.
2. **Próximo — item 2:** API pública de inventário de processos com snapshots e status por campo, identidade PID + starttime e tolerância a processos que desaparecem durante a coleta.
3. Migrar o inventário de examples/htop.c para a API pública de processos, removendo o parsing duplicado.
4. Adicionar árvore de processos, threads, busca e filtros avançados, sinais, nice e afinidade de CPU com confirmação, autorização e testes.
5. Cobrir PID reutilizado, comm com parênteses, linhas truncadas, namespaces, processos zumbis e limites de permissão com fixtures determinísticas.
6. Considerar exportação remota somente com threat model, autenticação e configuração explícita.

## Referências primárias

- htop README e build: https://github.com/htop-dev/htop
- Glances documentation: https://glances.readthedocs.io/
- procps-ng: https://gitlab.com/procps-ng/procps
- Linux procfs documentation: https://docs.kernel.org/filesystems/proc.html
- proc(5): https://man7.org/linux/man-pages/man5/proc.5.html
- proc_pid_stat(5): https://man7.org/linux/man-pages/man5/proc_pid_stat.5.html
- sysfs(5): https://man7.org/linux/man-pages/man5/sysfs.5.html

As referências são pontos de estudo e não certificam equivalência funcional. A disponibilidade de cada recurso no CPU Reader deve ser comprovada por implementação, testes e documentação locais.
