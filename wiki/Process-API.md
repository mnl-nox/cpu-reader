# API pública de processos

**Estado:** API beta em implementação; ABI ainda não estabilizada.

Inclua `cpu_process.h`. A API é independente da UI e não depende de ncurses/GTK. O contexto captura a raiz de procfs no momento da criação; configure `CPU_READER_PROC_ROOT_PATH` antes de criar o contexto e nunca altere o ambiente concorrentemente com a coleta.

## Exemplo

```c
#include <stdio.h>
#include "cpu_process.h"

int main(void) {
    cpu_process_context_t *context = cpu_process_context_create();
    cpu_process_options_t options;
    cpu_process_snapshot_t snapshot;
    size_t i;

    if (!context) return 1;
    cpu_process_options_init(&options);

    if (cpu_process_collect(context, &options, &snapshot) != 0) {
        cpu_process_context_destroy(context);
        return 1;
    }

    for (i = 0; i < snapshot.process_count; ++i) {
        const cpu_process_entry_t *p = &snapshot.processes[i];
        printf("%ld %s %.1f%% %.1f MiB\n",
               (long)p->pid, p->command, p->cpu_percent,
               (double)p->rss_bytes / 1048576.0);
    }

    cpu_process_snapshot_destroy(&snapshot);
    cpu_process_context_destroy(context);
    return 0;
}
```

Compile:

```sh
make core
cc -std=c99 -Wall -Wextra -Wpedantic -Iinclude app.c -L. -lcpu -o app
```

## Modelo de dados

| Campo | Semântica |
|---|---|
| `pid`, `ppid`, `tgid` | Identidade do processo e relações de parentesco |
| `starttime_ticks` | Identidade temporal do PID; use junto com PID para detectar reutilização |
| `state` | Estado reportado em `/proc/[pid]/stat` |
| `uid`, `user` | UID real e nome resolvido via NSS, com fallback numérico |
| `thread_count` | Quantidade de threads reportada pelo kernel |
| `cpu_time_ticks` | Soma de utime + stime em USER_HZ |
| `cpu_percent` | Percentual calculado entre snapshots monotônicos; pode exceder 100% em processos multithread |
| `virtual_bytes`, `rss_bytes` | Memória virtual e RSS em bytes |
| `memory_percent` | RSS / MemTotal da visão de procfs, não necessariamente limite de cgroup |
| `nice_value` | Nice reportado pelo kernel |
| `name`, `command` | Comm e cmdline sanitizados para exibição |

A primeira amostra e qualquer PID novo/reutilizado/reaparecido recebem `CPU_PROCESS_METRIC_BASELINE`. O CPU% só é válido quando existem deltas do processo e do contador total do sistema no mesmo intervalo.

## Ownership e estados

- `cpu_process_context_create()` cria contexto com tabela de amostras para deltas.
- Contexto pertence ao chamador; não compartilhe simultaneamente entre threads.
- `cpu_process_collect()` aloca `snapshot.processes`; libere com `cpu_process_snapshot_destroy()`.
- Snapshot `PARTIAL` significa que alguns processos desapareceram, ficaram inacessíveis ou tinham campos incompletos durante a leitura.
- `skipped_count` contabiliza entradas que não puderam ser lidas como processos.
- `include_threads=1` enumera cada TID em `/proc/[pid]/task/[tid]`; nesses registros `pid` é o TID e `tgid` identifica o líder. O cmdline é compartilhado a partir do líder. Ações mutáveis devem permanecer desabilitadas para linhas de thread nesta versão.
- O limite padrão é 8192 entradas; opções podem elevar até 65536. Limites evitam crescimento ilimitado de memória.

## Ações mutáveis

A API fornece:
- `cpu_process_send_signal(pid, starttime_ticks, signal, error)`
- `cpu_process_set_nice(pid, starttime_ticks, nice, error)`
- `cpu_process_set_affinity(pid, starttime_ticks, cpu_ids, count, error)`

Cada operação valida a identidade PID + starttime antes da ação. Sinais usam pidfd quando o kernel oferece suporte. Após abrir o pidfd, a API revalida PID + starttime antes de enviar o sinal; o pidfd então fixa a identidade do processo mesmo se o PID for reutilizado. Em kernels sem pidfd, o fallback faz nova verificação antes de `kill()`, mas ainda existe uma pequena janela de corrida entre verificação e syscall. `setpriority` e `sched_setaffinity` também dependem das permissões normais do kernel e não são operações atômicas com a verificação de identidade.

A biblioteca nunca eleva privilégios, não executa shell e não envia sinais automaticamente. A UI deve pedir confirmação para ações destrutivas e mostrar claramente erros EPERM/EACCES.

## Interface ncurses

O frontend `make htop` consome esta API pública. Teclas implementadas:
- `F5`: alterna a árvore hierárquica de processos; `Space` expande/recolhe os descendentes do processo selecionado.
- `t`: alterna entre processos e tarefas/threads (TID/TGID).
- `F6`: alterna ordenação por CPU, memória, PID, usuário, nice e CPU ticks acumulados.
- `c`: alterna colunas padrão/estendidas (nice, threads e CPU ticks).
- `/`: filtro por comando, usuário, nome ou PID.
- `F7`: altera nice dentro de -20..19.
- `F8`: define uma lista de CPUs para afinidade.
- `F9`: seleciona SIGTERM, SIGINT ou SIGKILL e exige confirmação explícita.

Ações mutáveis ficam desabilitadas no modo threads. O kernel continua sendo a autoridade final para permissões; a interface não eleva privilégios. A árvore é montada a partir de PPID, preserva processos órfãos/inacessíveis como raízes e ordena irmãos pelo critério ativo. A seleção é preservada entre refreshes por PID + starttime, evitando que uma mudança na ordenação selecione silenciosamente outro processo.

## Segurança e limites

- A coleta é somente leitura; processos podem desaparecer entre `stat`, `status` e `cmdline`.
- `comm` pode conter espaços e parênteses; o parser usa o último delimitador `)` de `stat`.
- UID, command line e nome são dados não confiáveis. A UI deve sanitizar antes de renderizar.
- A visão de procfs pode ser filtrada por namespaces, hidepid, containers e permissões.
- CPU% depende de USER_HZ e amostras consecutivas; não é tempo real instantâneo.
- A API enumera threads individualmente quando solicitado, mas não fornece árvore de processos pronta; os consumidores podem construir a árvore com PPID, tratando pais ausentes.

## Fixtures

`CPU_READER_PROC_ROOT_PATH` aponta para uma raiz de procfs alternativa para testes. Configure antes de criar o contexto. Não use essa variável para escolher alvos de ações mutáveis: ações sempre validam a identidade na raiz real `/proc`.

O teste determinístico cobre IDs, comm com parênteses, cmdline NUL-separated, status/UID, RSS/VSZ, baseline, delta de CPU, reutilização de PID e rejeição de identidade obsoleta.
