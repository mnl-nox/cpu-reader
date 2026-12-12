# Guia de validação

A validação combina testes funcionais, portabilidade, sanitizers, análise estática e smoke tests do frontend e do pacote.

## Ambiente Debian/Ubuntu

~~~sh
sudo apt update
sudo apt install -y git build-essential gcc clang make cppcheck pkg-config libncurses-dev libgtk-4-dev dpkg-dev desktop-file-utils xvfb python3
~~~

## Fluxo de validação local

~~~sh
git clone https://github.com/mnl-nox/cpu-reader.git
cd cpu-reader
make clean
make test
make test-system-telemetry
make test-process
make htop
python3 tests/test_htop_smoke.py
make clean
make htop CFLAGS="-std=c99 -Wall -Wextra -Wpedantic -Iinclude -fsanitize=address,undefined -fno-omit-frame-pointer" LDFLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"
ASAN_OPTIONS=detect_leaks=1 python3 tests/test_htop_smoke.py
make test-sanitize
make test-security
make test-portable
cppcheck --enable=warning,style,performance,portability --error-exitcode=1 --inline-suppr --std=c99 -Iinclude src tests examples bench
make benchmark
make telemetry
~~~

Alguns alvos executam limpeza automática; não os execute em paralelo no mesmo diretório de trabalho.

## Monitor interativo ncurses

~~~sh
make htop
python3 tests/test_htop_smoke.py
~~~

O smoke test cria um pseudo-terminal, confirma que o monitor renderiza o cabeçalho, alterna árvore/expand-collapse, thread view, colunas estendidas e ordenação, e envia a tecla de saída. Ele valida os caminhos básicos de interação e encerramento; não substitui testes unitários de parser, testes de ações mutáveis com permissões controladas nem inspeção manual de usabilidade. A API de processos possui fixtures determinísticas para parsing de `stat` com parênteses, cmdline NUL-separated, UID, memória, baseline/delta de CPU, PID reuse e rejeição de identidade obsoleta.

## Frontend GTK4 e pacote Debian

~~~sh
make gtk-monitor
make test-gtk
make test-gtk-ui
make package-deb
desktop-file-validate packaging/debian/cpu-reader.desktop
dpkg-deb --info build/cpu-reader_*.deb
dpkg-deb --contents build/cpu-reader_*.deb
sudo apt install ./build/cpu-reader_*.deb
cpu-reader --version
cpu-reader --help
~~~

O teste de UI deve ser executado em ambiente com servidor gráfico ou Xvfb. A inspeção manual deve confirmar que o uso agregado é atualizado, que os dados indisponíveis são indicados claramente e que a janela permanece utilizável em resoluções menores.

## Docker, Podman e Kubernetes

O arquivo `Containerfile` define dois estágios:
- `test`: compiladores, ncurses, Python e Cppcheck; compila o projeto e executa testes funcionais, PTY e análise estática.
- `runtime`: imagem Debian mínima com o monitor ncurses e usuário numérico não privilegiado.

Execute localmente:

~~~sh
# Docker
docker build -f Containerfile --target test -t cpu-reader:test .
docker run --rm cpu-reader:test
docker build -f Containerfile --target runtime -t cpu-reader:runtime .
docker run --rm --entrypoint /usr/bin/ldd cpu-reader:runtime /usr/local/bin/cpu-reader-htop

# Podman
podman build -f Containerfile --target test -t cpu-reader:test .
podman run --rm cpu-reader:test
podman build -f Containerfile --target runtime -t cpu-reader:runtime .
podman run --rm --entrypoint /usr/bin/ldd cpu-reader:runtime /usr/local/bin/cpu-reader-htop
~~~

Para Kubernetes, carregue a imagem de testes em um cluster local (ex.: kind) e execute o Job:

~~~sh
kind load docker-image cpu-reader:test
kubectl apply -f deploy/kubernetes/validation-job.yaml
kubectl wait -n cpu-reader --for=condition=complete job/cpu-reader-validation --timeout=300s
kubectl logs -n cpu-reader job/cpu-reader-validation
~~~

O workflow `.github/workflows/container-validation.yml` automatiza Docker, Podman e um cluster kind/Kubernetes. O Job não usa `hostPID`, `hostPath`, capabilities adicionais nem token de ServiceAccount. Ele valida a biblioteca e o frontend dentro do namespace/container; **não** valida telemetria do host físico nem é um DaemonSet de monitoramento de nós. Para observabilidade do host em Kubernetes, será necessário um deployment separado com política explícita de acesso a procfs/cgroups e revisão de segurança.

## Critérios de aceitação

- A API legada retorna dados válidos ou valores de erro documentados.
- A API de telemetria retorna snapshots versionados e estados por domínio; fixtures determinísticas cobrem IDs esparsos e hotplug de CPU, campos extras, overflow, linhas truncadas, baseline/regressão, frequência por CPU, RAM/MemFree fallback, swap, PSI, loadavg, loopback, remoção/reaparecimento de interfaces/dispositivos, rede e I/O de bloco.
- O relatório de diagnóstico distingue valor válido, baseline, indisponibilidade e falha por métrica.
- O teste concorrente usa contextos independentes; compartilhar um contexto entre threads exige sincronização externa.
- Snapshots retornados por <code>cpu_get_info()</code> são liberados com <code>cpu_free_info()</code>.
- Uso da CPU fica entre 0 e 100; a primeira amostra estabelece baseline.
- Temperatura e frequência ausentes retornam <code>-1.0f</code>.
- <code>physical_cores == 0</code> indica topologia física desconhecida/indisponível, não ausência de núcleos.
- Falhas em testes funcionais, sanitizers, hardening ou análise estática bloqueiam uma release.
- O pacote declara as dependências necessárias, instala sem erro e executa os smoke tests CLI e GUI.
- A API de telemetria do sistema passa os testes de fixtures em GCC/Clang e sanitizers.
- O monitor ncurses compila com GCC/Clang e conclui o teste PTY sem falha.
- A saída de nomes/argumentos de processos é sanitizada contra caracteres de controle antes de chegar ao terminal.
- A API de processos identifica instâncias por PID + starttime; ações verificam identidade e dependem das permissões normais do kernel. O fallback sem pidfd mantém uma pequena janela de corrida documentada.
- A árvore trata processos órfãos e relações inconsistentes sem presumir que todo PPID esteja visível.
- A visualização de threads identifica TID/TGID e mantém ações mutáveis desabilitadas nesse modo.

## CI e release

O pipeline de integração inclui quatro conjuntos de evidência: CI principal (GCC/Clang, testes, sanitizers, hardening, ARM64, ARMv7/QEMU, ncurses/PTY, GTK4 e pacote Debian), auditoria Ubuntu/Fedora/Alpine, validação Docker/Podman/kind e publicação do site. QEMU é validação por emulação, não teste em hardware ARM nativo.

Após merge na `main`, o workflow de versionamento aguarda CI principal, auditoria de distribuições e validação de containers concluírem com sucesso para o mesmo SHA. Commits `feat:` criam incremento MINOR; `fix:`, `bugfix:` e `refactor:` criam PATCH. Tipos como `docs:` e `ci:` não criam versão. O mesmo workflow cria a tag anotada e publica a GitHub Release a partir de `CHANGELOG.md`; falha, ausência de workflow ou timeout bloqueiam a publicação. A publicação do site e artefatos temporários não são releases binárias. Consulte [RELEASING.md](RELEASING.md) para o contrato operacional.

## Matriz de suporte por distribuição

Consulte [doc/support-matrix.md](doc/support-matrix.md) para separar ambientes efetivamente executados na CI de ambientes apenas esperados. A matriz não implica suporte certificado a todo kernel, hardware ou variante de distribuição.

O workflow `.github/workflows/distro-audit.yml` executa o núcleo e os testes funcionais em Ubuntu, Fedora e Alpine/musl. Falhas de build/teste devem ser corrigidas ou explicitamente justificadas antes de declarar uma plataforma suportada. Não use apenas o sucesso da compilação como evidência de funcionamento correto.
