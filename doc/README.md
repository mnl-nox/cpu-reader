# Índice da documentação técnica

Este índice organiza a documentação por tarefa e identifica a fonte de verdade para o comportamento implementado. O CPU Reader permanece em beta; recursos no roadmap não devem ser tratados como disponíveis.

## Comece por aqui

- [README principal](../README.md) — visão geral, escopo, quick start, recursos implementados e limites.
- [Guia de compilação e instalação](../BUILD.md) — dependências, alvos Make, frontends e pacote Debian.
- [Guia de validação](../VALIDATION.md) — testes locais, Docker, Podman, Kubernetes e critérios de aceite.
- [Tutorial de uso](../wiki/Tutorial.md) — instalação e interpretação das métricas.
- [Perguntas frequentes](../wiki/FAQ.md) — instalação, métricas, segurança e limitações.
- [Referência da API C](../wiki/API.md) — funções, ownership e concorrência.
- [API de diagnóstico](../wiki/Diagnostic-API.md) — estados, erros e proveniência.
- [API de telemetria do sistema](../wiki/System-Telemetry-API.md) — snapshots, CPU lógica, RAM, PSI, rede e I/O de bloco.
- [API pública de processos](../wiki/Process-API.md) — inventário, threads, identidade PID + starttime e ações protegidas.
- [Guia de QA e relatórios](qa-and-reporting.md) — níveis de evidência, relatório reproduzível e bloqueios de release.

## Arquitetura e requisitos

- [Arquitetura atual](arquitetura.md)
- [Comparação de engenharia Open Source](engineering-reference.md)
- [Requisitos funcionais](requerimentos.md)
- [Requisitos não funcionais](requisitos-nao-funcionais.md)
- [Registros de decisões arquiteturais (ADRs)](architecture-decision-records.md)
- [Diagramas UML](uml-diagrams.md)
- [Roadmap de telemetria do sistema](system-telemetry-roadmap.md)
- [Design da API de telemetria](telemetry-api-design.md) — documento de decisões e contratos; distinguir propostas de funcionalidades implementadas.

## Diagnóstico, plataforma e segurança

- [Diagnóstico de hardware e limites de confiança](diagnostico-hardware.md)
- [Matriz de suporte Linux](support-matrix.md)
- [Política de segurança](../SECURITY.md)
- [Modelo de segurança CI/CD](ci-cd-security.md)

## Build, CI/CD e releases

- [Política de versionamento e publicação](../RELEASING.md) — SemVer, Conventional Commits, gates por SHA, artefatos e publicação.
- [Histórico de alterações](../CHANGELOG.md)
- [Releases publicadas](https://github.com/mnl-nox/cpu-reader/releases)
- [Tags Git](https://github.com/mnl-nox/cpu-reader/tags)
- [Execuções de CI/CD](https://github.com/mnl-nox/cpu-reader/actions)
- [Site do projeto](https://mnl-nox.github.io/cpu-reader/)

## Operação e contribuição

- [Como contribuir](../CONTRIBUTING.md)
- [Issues abertas](https://github.com/mnl-nox/cpu-reader/issues)
- [Pull requests](https://github.com/mnl-nox/cpu-reader/pulls)

## Fonte de verdade e política de evidência

O comportamento disponível deve ser confirmado nos cabeçalhos públicos de `include/`, na implementação em `src/`, nos testes em `tests/` e nos alvos do `Makefile`. A documentação descreve esses contratos e seus limites.

Em caso de divergência, abra uma issue e corrija o código ou a documentação. O roadmap define capacidades planejadas e critérios de aceite; não constitui promessa de implementação.

Relatórios de validação devem registrar o SHA, ambiente, comandos realmente executados, resultados, jobs ignorados e limitações. Não classifique testes não executados como aprovados. Para APIs beta, não prometa estabilidade de ABI.
