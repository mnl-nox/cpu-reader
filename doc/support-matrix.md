# Matriz de suporte Linux

## Escopo

CPU Reader é uma biblioteca C99/POSIX-oriented para Linux que coleta observações disponíveis em `/proc` e `sysfs`. Não é realista prometer que toda métrica estará disponível em toda distribuição, kernel, arquitetura, máquina virtual ou contêiner.

## Matriz de validação automatizada

| Ambiente | Compilação/testes do núcleo | Status da evidência |
|---|---|---|
| Ubuntu LTS, GCC | `make test` | CI nativa |
| Ubuntu LTS, Clang | `make test` | CI nativa |
| Ubuntu LTS, sanitizers | `make test-sanitize` | CI |
| Ubuntu LTS, hardening | `make test-security` | CI |
| Ubuntu LTS, ARM64 | `make test` | Runner nativo quando disponível |
| ARMv7 Linux | testes cross-compiled sob QEMU | Emulação; não comprova hardware físico |
| Docker | build e execução do estágio test + runtime dependency check | CI containerizada |
| Podman | build e execução do estágio test + runtime dependency check | CI containerizada |
| kind/Kubernetes | Job de validação em cluster local | Não valida hostPID/host procfs nem telemetria do nó |
| Fedora (imagem corrente) | `make test` | Smoke test de distribuição |
| Alpine Linux / musl (imagem corrente) | `make test` | Smoke test de libc alternativa |

O workflow `.github/workflows/distro-audit.yml` mantém os smoke tests de distribuição. A versão das imagens de Fedora/Alpine é móvel; para reproduções de auditoria, registre o digest da imagem e o SHA do commit usado no run. O resultado da CI é a evidência primária; esta tabela não substitui a inspeção do histórico dos workflows.

## Frontends e API de processos

O monitor interativo de processos compila em Linux com ncurses e consome a API beta pública de processos. Os controles incluem árvore expansível, enumeração de threads, ordenação, filtro, colunas estendidas e ações protegidas por permissões do kernel. A presença dessas funções não implica paridade completa com htop; layouts persistentes, navegação de busca avançada e configuração completa de teclas/ajuda continuam pendentes. Consulte [API de processos](../wiki/Process-API.md).

## Dependências

- Compilador GCC ou Clang com suporte ao modo C99 e à extensão de TLS usada pela API legada.
- GNU Make e libc Linux.
- `ncurses` apenas para o monitor terminal.
- GTK4 e `pkg-config` apenas para a interface desktop.
- Ferramentas de empacotamento Debian apenas para gerar o pacote `.deb`.

O núcleo não deve exigir privilégios de root para as operações normais. A disponibilidade de sensores depende das interfaces e permissões expostas pelo host.

## API de diagnóstico

A API aditiva `include/cpu_diagnostics.h` registra status individual para uso agregado, temperatura, frequência e processos executáveis. A leitura de temperatura é rejeitada fora de 0–250 °C e frequência fora de 0–20.000 MHz como filtro de sanidade, não como especificação do fabricante. `CPU_DIAG_BASELINE` não deve ser interpretado como utilização medida. O campo `source` registra o caminho procfs/sysfs selecionado quando disponível; para temperatura, `sensor_type` informa o tipo declarado pela zona ou `explicit override`. Esses campos identificam a interface consultada, não provam a existência de um sensor físico, sua calibração ou a integridade do host. Consulte [diagnóstico de hardware](diagnostico-hardware.md).

## Semântica de métricas ausentes

- Temperatura e frequência indisponíveis: `-1.0f`, conforme a API legada. A descoberta automática de temperatura cobre zonas em `/sys/class/thermal`, não `/sys/class/hwmon` nesta versão.
- Processos indisponíveis: `-1`, conforme a API legada.
- Topologia física desconhecida: `physical_cores == 0`.
- Primeira amostra de uso: estabelece baseline e retorna `0.0f`.

Não converta sentinelas em zero nem interprete ausência de sensor como temperatura normal. Consulte [SECURITY.md](../SECURITY.md) antes de usar os dados em auditorias de máquina.

## Critérios de declaração de suporte

Uma plataforma só deve ser descrita como validada quando:
1. A compilação e os testes automatizados passaram num ambiente identificável.
2. As métricas opcionais ausentes e os erros de leitura foram exercitados por fixtures.
3. A arquitetura e o tipo de validação (nativo ou emulado) estão registrados.
4. A documentação não extrapola o resultado observado para todo hardware da mesma família.

## Fora do escopo de garantia

A biblioteca não fornece atestação de integridade de firmware/kernel, não garante acesso a sensores escondidos pelo hypervisor e não substitui ferramentas de diagnóstico específicas do fabricante.
