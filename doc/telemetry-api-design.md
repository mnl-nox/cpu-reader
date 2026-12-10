# Contrato proposto da API de telemetria de sistema

**Estado:** contrato de engenharia em implementação experimental; a API inicial já existe em include/cpu_system_telemetry.h e src/cpu_system_telemetry.c, mas ainda não está estabilizada para ABI/release.  
**Escopo:** item 1 do roadmap de entrega do CPU Reader.  
**Compatibilidade:** aditiva; não altera layouts nem semântica dos símbolos legados em `cpu.h`.

## 1. Objetivo

Fornecer uma API C99 para coletar telemetria Linux em uma única biblioteca, sem dependência de GTK, ncurses, systemd, privilégios de root ou serviços externos. Os frontends devem consumir snapshots públicos; não devem fazer parsing independente de `/proc` e `sysfs`.

O snapshot pode ser parcial: uma falha de sensor ou interface não descarta métricas válidas de outros domínios.

## 2. Domínios do primeiro item

| Domínio | Fonte primária | Resultado |
|---|---|---|
| CPU por processador lógico | `/proc/stat`, `/sys/devices/system/cpu` | ID real, uso percentual e frequência atual quando exposta |
| Temperatura | `/sys/class/thermal`, hwmon | Temperatura de pacote/CPU quando a associação puder ser demonstrada |
| Memória e swap | `/proc/meminfo` | bytes totais, disponíveis/livres, usados e percentuais |
| Load average e runnable | `/proc/loadavg` | médias 1/5/15 min, processos runnable/total e último PID |
| Pressão (PSI) | `/proc/pressure/cpu`, `memory`, `io` | avg10/avg60/avg300 e total em microssegundos |
| Rede | `/proc/net/dev` | RX/TX absolutos em bytes e taxas em bytes/s |
| I/O de bloco | `/proc/diskstats` | bytes lidos/escritos e taxas por dispositivo |

A capacidade de filesystem é uma métrica distinta de throughput de bloco. Não será rotulada como I/O. GPU, SMART, temperatura de disco, cgroups e fontes que exigem privilégios ficam fora deste primeiro item.

## 3. Contratos transversais

### 3.1 Estados por métrica

Cada domínio e cada elemento enumerado deve possuir estado independente:

- `CPU_TELEMETRY_OK`: valor validado nesta amostra.
- `CPU_TELEMETRY_BASELINE`: primeira amostra ou reinício de identidade; ainda não há delta.
- `CPU_TELEMETRY_UNAVAILABLE`: fonte ou capacidade não existe/está desabilitada.
- `CPU_TELEMETRY_ERROR`: leitura, parsing, validação ou cálculo falhou.
- `CPU_TELEMETRY_PARTIAL`: parte dos campos/elementos foi coletada, mas outro subconjunto falhou.

Zero é um valor válido apenas quando lido e validado como zero. Ausência nunca será convertida em zero ou em percentual inventado.

### 3.2 Timestamp e taxas

- Usar `clock_gettime(CLOCK_MONOTONIC)` para timestamps e intervalos.
- Guardar timestamp em nanossegundos monotônicos; não interpretar como horário civil.
- Taxas só existem após duas amostras válidas da mesma identidade.
- Se o contador regredir, a identidade desaparecer/reaparecer ou o intervalo for zero, marcar somente aquele delta como `BASELINE` ou `ERROR`, conforme a causa.
- Não calcular taxa usando relógio de parede.

### 3.3 Ownership e limites

- O contexto de amostragem pertence ao consumidor e mantém estado anterior para deltas.
- Snapshot pertence ao consumidor; deve ter funções explícitas de init/destroy.
- Arrays de CPUs, interfaces e dispositivos são alocados pela biblioteca e liberados pelo destroy correspondente.
- Definir limites máximos para contagem de elementos, tamanho de nomes e buffers de parsing. Exceder limites produz erro explícito, nunca truncamento silencioso de identidade.
- Não retornar ponteiros para buffers temporários nem manter referências a variáveis do consumidor.
- Não copiar estruturas que contenham ponteiros sem uma operação de clone documentada.

### 3.4 Concorrência

- Contextos distintos podem ser usados em threads diferentes.
- Um mesmo contexto e um mesmo snapshot não podem ser acessados simultaneamente sem sincronização externa.
- Não alterar variáveis de ambiente de override durante a coleta.
- A biblioteca não cria threads nem agenda coleta em background.

### 3.5 Proveniência e unidades

Cada métrica deve expor fonte/interface, unidade, timestamp e estado. Strings de fonte são informativas e não constituem atestação de hardware. A API não deve afirmar que uma temperatura é por núcleo se o kernel só expõe um sensor de pacote sem associação inequívoca.

## 4. Identidade e semântica por domínio

### CPU

- IDs lógicos são lidos dos nomes/linhas reais; não presumir sequência contígua começando em zero.
- A identidade de amostra inclui o ID lógico. CPUs hotplugged ou removidas não devem deslocar amostras de outras CPUs.
- Uso por CPU deriva de deltas dos contadores daquela linha `cpuN`; primeira amostra é baseline.
- Frequência deve preferir o caminho cpufreq específico da CPU. `/proc/cpuinfo` é fallback apenas para a observação que realmente representa; não replicar um único valor por todos os núcleos.
- Sensores térmicos só serão associados a CPU específica se a fonte fornecer essa relação. Sensores package-level permanecem package-level.

### Memória, swap e PSI

- RAM usada deve ser derivada de `MemTotal - MemAvailable` quando `MemAvailable` existir; não somar `Buffers`/`Cached` novamente.
- Fallback para `MemFree` só poderá ser usado com status/fonte distintos, nunca apresentado como semanticamente idêntico a `MemAvailable`.
- Swap usada = total - livre, com validação de consistência.
- Percentuais exigem denominador positivo e aritmética sem overflow.
- PSI é opcional e cada arquivo/linha tem estado próprio. Ausência de PSI não invalida RAM ou swap.
- `/proc` normalmente descreve a visão do host; limites de cgroup podem alterar a memória efetivamente disponível ao processo. Não alegar escopo de container sem coletor cgroup explícito.

### Rede

- Preservar nome da interface e contadores RX/TX absolutos.
- Loopback deve ser controlado por opção explícita; padrão documentado e consistente.
- Interfaces que desaparecem ou reiniciam contadores invalidam apenas seu delta.
- Taxa é bytes/s, calculada com timestamp monotônico e identidade da interface.

### Armazenamento

- Usar contadores por dispositivo de `/proc/diskstats`.
- Separar bytes absolutos, operações e taxas; não confundir capacidade de filesystem com throughput.
- A conversão de setores para bytes deve seguir a semântica documentada do kernel e ter overflow verificado.
- Dispositivos virtuais, device-mapper, partições e discos físicos podem representar camadas sobrepostas; não somar todos automaticamente em um total sem política explícita para evitar dupla contagem.

## 5. Forma de API e estado da implementação

A implementação inicial usa o cabeçalho dedicado, `include/cpu_system_telemetry.h`, com:

1. enum de estado e enum de unidade;
2. estruturas tipadas para CPU lógica, memória/swap, PSI, interface de rede e dispositivo de bloco;
3. snapshot versionado com `struct_size` e `abi_version`;
4. contexto opaco criado/destruído explicitamente;
5. opções de coleta (incluindo loopback e limites);
6. funções explícitas de init/destroy do snapshot e de criação/destruição do contexto;
7. função de coleta que retorna sucesso de montagem mesmo com métricas parciais, reservando erro de retorno para argumentos/estado global inválidos.

Os símbolos e layouts atuais são experimentais. A versão inicial usa arrays fixos limitados e estruturas caller-owned, em vez de contexto opaco e arrays alocados dinamicamente descritos na proposta original. Essa decisão reduz ownership oculto e simplifica a primeira ABI, mas aumenta o tamanho das estruturas; deverá ser revista antes da estabilidade ABI. O cabeçalho é instalado pelo pacote beta e os testes de consumidor estão sendo integrados.

## 6. Plano de implementação e gates

| Fase | Escopo | Gate |
|---|---|---|
| A | Revisar este contrato e aprovar ADR | Sem símbolos públicos prematuros |
| B | CPU por processador lógico | Fixtures com IDs esparsos, baseline, regressão, overflow, hotplug |
| C | RAM, swap e PSI | Fixtures válidas, parciais, ausentes e inconsistentes |
| D | Rede e I/O de bloco | Fixtures para deltas, reset, remoção, identidade e overflow |
| E | Integrar API aos frontends | Frontends sem parsing duplicado; indisponibilidade visível |
| F | Validar e entregar | GCC, Clang, ASan/UBSan, hardening, Cppcheck, CI multi-arquitetura e documentação |

Cada fase deve atualizar changelog, arquitetura, guia de validação e este roadmap. Não avançar de fase se o gate anterior falhar.

## 7. Segurança e privacidade

- Coleta somente leitura; nenhum comando externo, shell, escalada de privilégio ou escrita em sysfs.
- Validar nomes e comprimentos antes de compor caminhos; evitar traversal e truncamento de caminho.
- Abrir fontes com tratamento explícito de erros, linhas truncadas e conteúdo malformado.
- Limitar memória e tempo de parsing; não confiar em contadores, nomes de interfaces ou nomes de dispositivos.
- Não registrar identificadores desnecessários nem despejar conteúdo integral de procfs/sysfs em logs.
- Sanitizar qualquer texto externo antes de renderizar em terminal.
- A coleta deve funcionar com privilégios do usuário normal; permissões restritas resultam em estado explícito.

## 8. Estado atual e critério de conclusão do item 1

A implementação dos coletores, fixtures e integração dos frontends está concluída na PR #57. A matriz de release, CI multi-arquitetura e auditoria de distribuições está sendo executada no SHA final da branch. A API permanece beta até a publicação e estabilização formal da ABI; o item 1 só será marcado como entregue após o merge.

O item 1 só será considerado entregue quando todos os domínios definidos na seção 2 estiverem implementados na biblioteca pública, cobertos por fixtures determinísticas e integrados aos frontends suportados; a API legada permanecer compatível; todos os gates de CI passarem; a documentação e o changelog refletirem exatamente o comportamento implementado; e o PR de entrega for mesclado.

A entrega do item 2 permanece bloqueada até esse critério ser satisfeito.
