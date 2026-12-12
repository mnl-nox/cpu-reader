# Guia de QA, validação e relatórios

## 1. Objetivo

Este documento padroniza a validação de alterações no CPU Reader e a comunicação de resultados técnicos sem extrapolar as evidências. O projeto está em beta. O comportamento implementado deve ser verificado no código, nos testes e na CI; recursos do roadmap não devem ser apresentados como funcionalidades disponíveis.

## 2. Camadas de validação

| Camada | Comando / evidência | O que demonstra | O que não demonstra |
|---|---|---|---|
| Build do núcleo | `make clean && make core` | Compilação da biblioteca no ambiente atual | Correção funcional completa ou suporte a todo hardware |
| Testes funcionais | `make test` | Passagem dos testes incluídos para CPU, plataforma, diagnóstico e concorrência | Cobertura de todos os kernels e equipamentos |
| API de telemetria | `make test-system-telemetry` | Contratos e fixtures dos coletores cobertos pelo alvo | Disponibilidade de cada sensor em todo host |
| API de processos | `make test-process` | Parsing, identidade PID/starttime, baseline/delta e fixtures cobertas | Inventário sem perdas em um sistema em constante mudança |
| Monitor ncurses | `make htop` e `python3 tests/test_htop_smoke.py` | Build e fluxos de interação exercitados via pseudo-terminal | Usabilidade visual completa ou paridade com htop |
| Sanitizers | `make test-sanitize` | Problemas detectados por ASan/UBSan nos caminhos exercitados | Ausência absoluta de bugs |
| Hardening | `make test-security` | Build/testes com flags de proteção configuradas | Auditoria de segurança completa |
| Portabilidade | `make test-portable` e CI multi-arquitetura | Evidência nos toolchains/arquiteturas efetivamente executados | Teste em hardware nativo quando executado sob emulação |
| GTK4 | `make gtk-monitor`, `make test-gtk`, `make test-gtk-ui` | Compilação e smoke tests da interface | Usabilidade visual em todos os ambientes gráficos |
| Pacote Debian | `make package-deb`, `dpkg-deb --info`, instalação e smoke tests | Integridade básica do pacote local | Release assinada ou publicação oficial |
| Análise estática | Cppcheck conforme [VALIDATION.md](../VALIDATION.md) | Alertas detectados pela configuração executada | Prova formal de ausência de defeitos |
| Containers | Workflow `container-validation.yml` | Build/teste Docker e Podman, dependências de runtime e Job kind/Kubernetes | Telemetria do host físico ou deployment de produção |

Alvos que limpam e recompilam artefatos não devem ser executados simultaneamente no mesmo clone.

## 3. Fluxo recomendado para uma alteração

1. Relacionar a mudança a uma issue e registrar critérios de aceite.
2. Compilar o núcleo sem dependências gráficas.
3. Adicionar testes determinísticos para sucesso, entrada malformada, indisponibilidade, limites e falhas de I/O relevantes.
4. Executar `make test` e os alvos específicos das APIs alteradas.
5. Para parsing, memória, aritmética de contadores ou ownership, executar também sanitizers e hardening.
6. Se houver alteração no GTK4 ou empacotamento, executar os alvos correspondentes e validar o pacote.
7. Para o monitor de processos, exercitar árvore, expand/collapse, thread view, colunas, ordenação, filtro e encerramento via PTY; testar ações mutáveis com permissões controladas quando aplicável.
8. Se houver alteração no Containerfile ou manifesto, validar Docker, Podman e o Job Kubernetes, revisando usuário, capabilities, filesystem e ServiceAccount.
9. Inspecionar diff, mensagens de erro, documentação, compatibilidade da API e dados sensíveis.
10. Incluir no PR comandos realmente executados, resultado e limitações conhecidas.

Mantenha o PR em draft se compilação, testes ou evidências obrigatórias ainda estiverem incompletos.

## 4. Contrato mínimo para telemetria

Para métricas novas, documentar:

- Nome e significado exato da métrica.
- Unidade e intervalo válido.
- Fonte do sistema e escopo (host, namespace ou cgroup).
- Estado explícito: valor válido, baseline, indisponível ou erro.
- Timestamp e base temporal usados para taxas.
- Ownership, ciclo de vida e contrato de concorrência.
- Política para overflow, regressão de contadores, reinicialização e remoção de dispositivos.
- Testes com fixtures independentes do hardware do desenvolvedor.

Não converter indisponibilidade em zero. Não chamar capacidade de filesystem de I/O de disco. Não chamar contagem de processos runnable de inventário total de processos.

## 5. Segurança e semântica da API de processos

A API de processos e sua ABI são beta. Consumidores devem respeitar:

- Identificação de uma instância por PID + starttime, não apenas PID.
- Ownership explícito de snapshots e destruição com a função correspondente.
- Contextos de amostragem independentes; não compartilhar um contexto simultaneamente entre threads sem sincronização externa.
- Possibilidade de processos desaparecerem entre leituras de procfs.
- Sanitização de nomes e argumentos antes de renderização em terminal.
- Ações mutáveis sujeitas às permissões normais do kernel; a biblioteca não eleva privilégios.
- Uso de pidfd quando disponível e revalidação de identidade antes do envio de sinal. O fallback sem pidfd mantém uma pequena janela de corrida documentada.
- Confirmação explícita na interface para SIGTERM, SIGINT e SIGKILL.
- Ações desabilitadas na visualização de threads.

O Job Kubernetes é apenas validação em container. Não usa hostPID, hostPath, capabilities adicionais ou token de ServiceAccount; portanto, não prova leitura de telemetria do host.

## 6. Modelo de relatório de validação

Copie e preencha este modelo para um PR ou release candidate:

~~~text
CPU Reader — Relatório de validação
Data/hora:
Commit SHA:
Branch / PR:
Sistema e versão:
Kernel:
Arquitetura:
Compilador e versão:

Escopo da alteração:
Critérios de aceite:

Comandos executados:
- [comando]: PASS / FAIL / NÃO EXECUTADO
  Evidência / observação:

Workflows e run IDs:
- CI principal:
- Auditoria de distribuição:
- Containers / Kubernetes:
- Site (quando aplicável):
- Release (quando aplicável):

Testes:
- Build do núcleo:
- Testes funcionais:
- API de telemetria:
- API de processos:
- PTY:
- Sanitizers:
- Hardening:
- Portabilidade:
- GTK4:
- Pacote:
- Análise estática:
- Docker:
- Podman:
- Kubernetes:

Defeitos conhecidos:
Limitações de plataforma:
Dados omitidos/redigidos:
Conclusão:
~~~

Use **NÃO EXECUTADO** quando não houver evidência. Não marque um teste como aprovado com base apenas na expectativa de que a CI o execute. Registre o SHA exato: resultados de um commit anterior não validam automaticamente um commit posterior.

## 7. Estado técnico consolidado

Estado observado após a integração da PR #61:

### Implementado

- Biblioteca C99 para informações de CPU, uso agregado e diagnóstico por métrica.
- API beta de telemetria do sistema: CPU lógica, temperatura/frequência quando expostas, RAM/swap, PSI, load/runnable, rede e I/O de bloco.
- API beta de inventário de processos, com PID + starttime, métricas de CPU/memória, threads e ações controladas.
- Monitor ncurses básico e monitor interativo de processos com árvore, expand/collapse, thread view, seis critérios de ordenação, filtro, colunas estendidas, nice, afinidade e sinais com confirmação.
- Dashboard desktop GTK4.
- Empacotamento Debian, testes funcionais/fixtures, sanitizers, hardening, portabilidade e análise estática.
- Containerfile multi-stage, imagem de teste, imagem runtime não-root e Job de validação Kubernetes.
- CI para GCC/Clang, ARM/QEMU, GTK4/pacote, Ubuntu/Fedora/Alpine, Docker, Podman e kind/Kubernetes.
- Documentação técnica, site e política de publicação automatizada.

### Limitações conhecidas

- API de telemetria, API de processos e ABI não são estáveis; estruturas e contratos beta podem mudar antes de 1.0.
- O monitor ainda não tem paridade completa com htop: persistência de layouts de colunas, navegação de busca mais rica e configuração completa de teclado/ajuda continuam pendentes.
- A validação ARMv7 via QEMU é emulada, não teste em hardware ARM nativo.
- O Job Kubernetes não valida telemetria do host e não é um DaemonSet de produção.
- Sensores e métricas opcionais dependem de kernel, driver, permissões e namespace.
- As observações de procfs/sysfs não atestam integridade de hardware, firmware ou kernel.

### Evidência recente da CI

No SHA `57725a5963f1ba5c303763ce95b3bab43e2caf44` (12/12/2026), foram observados como concluídos com sucesso:

- CI principal — run 317.
- Auditoria de distribuições — run 276.
- Validação Docker/Podman/Kubernetes — run 34.
- Workflow de versionamento/tag — run 44.

Esses resultados são evidência daquele SHA e dos passos executados pelos workflows. Não significam que todo hardware, kernel, frontend ou caso de uso esteja certificado. Consulte o [histórico de Actions](https://github.com/mnl-nox/cpu-reader/actions) para logs e evidências atualizadas.

## 8. Política de relatórios gerados

O alvo `make telemetry` depende do sucesso de `make test` e grava um JSON local em `build/telemetry.json`. Esse arquivo é um resumo de execução, não um relatório forense nem uma certificação. Confirme commit, ambiente e logs associados antes de compartilhá-lo.

Não publique dados brutos de `/proc/cpuinfo`, variáveis de ambiente, nomes de host ou caminhos pessoais sem revisão. Prefira fixtures sintéticas e recortes mínimos.

## 9. Critérios de bloqueio

Não integrar uma alteração quando:

- o núcleo não compila com as flags padrão;
- testes relevantes falham ou não foram executados sem justificativa explícita;
- há comportamento indefinido, acesso fora dos limites ou vazamento confirmado;
- erros e indisponibilidade são silenciosamente convertidos em valores válidos;
- a documentação descreve como implementado um recurso apenas planejado;
- a API pública altera comportamento ou layout legado sem plano de compatibilidade;
- a configuração de containers amplia privilégios sem justificativa;
- o PR não registra limitações ou resultados verificáveis.

Para publicação estável, siga os gates exatos de SHA definidos em [RELEASING.md](../RELEASING.md).
