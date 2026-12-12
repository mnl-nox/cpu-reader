<div align="center">

<img src="site/assets/cpu-reader-logo.svg" width="88" height="88" alt="CPU Reader logo">

# CPU Reader

**Biblioteca C99 e ferramentas de observabilidade local para Linux**

Métricas de CPU, diagnóstico explícito, monitores de terminal e desktop, testes reproduzíveis e documentação de engenharia.

[![CI](https://github.com/mnl-nox/cpu-reader/actions/workflows/ci.yml/badge.svg)](https://github.com/mnl-nox/cpu-reader/actions/workflows/ci.yml)
[![Linux distribution audit](https://github.com/mnl-nox/cpu-reader/actions/workflows/distro-audit.yml/badge.svg)](https://github.com/mnl-nox/cpu-reader/actions/workflows/distro-audit.yml)
[![Container validation](https://github.com/mnl-nox/cpu-reader/actions/workflows/container-validation.yml/badge.svg)](https://github.com/mnl-nox/cpu-reader/actions/workflows/container-validation.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![Platform: Linux](https://img.shields.io/badge/platform-Linux-111827.svg)](doc/support-matrix.md)
[![Language: C](https://img.shields.io/badge/language-C99-00599C.svg)](doc/arquitetura.md)
[![Project status: Beta](https://img.shields.io/badge/status-beta-orange.svg)](CHANGELOG.md)

[Website](https://mnl-nox.github.io/cpu-reader/) · [Releases](https://github.com/mnl-nox/cpu-reader/releases) · [Documentation](doc/README.md) · [Build](BUILD.md) · [Validation](VALIDATION.md) · [Security](SECURITY.md) · [Contributing](CONTRIBUTING.md)

</div>

> **Status: Beta.** CPU Reader is evolving from a CPU information library into a local Linux observability toolkit. Public telemetry and process APIs are beta and their ABI is not stable. Roadmap items are not necessarily implemented. Never interpret unavailable metrics as zero.

## Overview

CPU Reader is a C99 project that reads information exposed by Linux through procfs and sysfs. It is designed as a local, low-privilege observability library with command-line and desktop frontends.

The repository contains:

- A static C library for CPU information, usage sampling and diagnostic reports.
- A basic ncurses CPU monitor.
- An interactive process monitor inspired by htop, backed by the public beta process API.
- An optional GTK4 desktop dashboard.
- System telemetry collectors for CPU, memory, pressure, network and block I/O.
- Functional, fixture, concurrency and pseudo-terminal tests; benchmarks; Debian packaging; and GitHub Actions automation.

The core library does not depend on ncurses or GTK4. Optional frontends are built separately.

## Implemented capabilities

- CPU model, feature flags and topology when exposed by the running system.
- Aggregate CPU utilization derived from successive `/proc/stat` samples.
- Optional temperature and current-frequency observations, depending on kernel interfaces, drivers and permissions.
- Diagnostic reports with explicit per-metric status, error information and source metadata where available.
- Beta system telemetry API for per-logical-CPU usage, CPU/package temperature, per-CPU frequency when exposed, RAM/swap, PSI, load average/runnable task counts, per-interface network counters/rates and per-block-device I/O counters/rates.
- Independent sampling contexts and documented ownership/concurrency contracts.
- Debian package generation, static library, public headers and pkg-config metadata.

### Interactive process monitor

The `examples/htop.c` frontend consumes the public beta process API and system telemetry API. Implemented controls include:

- Process inventory with PID, PPID, UID/user, state, CPU%, memory%, RSS/VSZ, nice and thread count.
- Hierarchical process tree with expand/collapse (`F5` / Space), plus per-thread enumeration mode (`t`) with TID/TGID identity preserved by the API.
- CPU, memory, PID, user, nice and accumulated CPU-tick sorting (`F6`).
- Default and extended process columns (`c`).
- Substring filtering across command, user, name and PID (`/`).
- Explicitly confirmed signal delivery (`F9`; SIGTERM, SIGINT or SIGKILL).
- Nice adjustment (`F7`) and CPU-affinity selection (`F8`), subject to kernel permissions.
- Selection continuity across refreshes using PID + starttime identity.
- System telemetry: logical CPU usage, RAM/swap, load, temperature when exposed, PSI, network and block-device rates.

The process API and ABI remain beta. The frontend is not at full feature parity with htop: persisted user-defined column layouts, richer search navigation, and complete keyboard/help configuration remain outstanding. Actions are disabled in thread view. See the [engineering comparison](doc/engineering-reference.md) and [Process API contract](wiki/Process-API.md).

## Quick start

### Core library

Requirements: Linux, GCC or Clang with C99 support, GNU Make and libc development headers.

~~~sh
git clone https://github.com/mnl-nox/cpu-reader.git
cd cpu-reader

make clean
make core
make test
~~~

The build produces `libcpu.a`.

### Terminal monitors

Install ncurses development files:

~~~sh
sudo apt install -y libncurses-dev
~~~

Basic CPU monitor:

~~~sh
make monitor
./build/cpu-monitor
~~~

Interactive process monitor:

~~~sh
make htop
./build/cpu-reader-htop
~~~

Keys: ↑/↓ select, F5 tree view, Space expand/collapse, / filter, F6 cycle six sort keys, t toggle thread view, c toggle extended columns, F7 adjust nice, F8 set CPU affinity, F9 choose and confirm a signal, and q/F10 quit.

The process monitor runs without root. The kernel enforces the caller's normal permissions for process signals.

### GTK4 desktop monitor

~~~sh
sudo apt install -y pkg-config libgtk-4-dev
make gtk-monitor
./build/cpu-reader-gtk
~~~

### Debian package

~~~sh
sudo apt install -y dpkg-dev
make package-deb
ls -lh build/cpu-reader_*.deb
~~~

A locally built package or CI artifact is not automatically an official release. Official release assets and checksums, when published, are listed on the [GitHub Releases page](https://github.com/mnl-nox/cpu-reader/releases).

## Minimal C example

~~~c
#include <stdio.h>
#include "cpu.h"

int main(void)
{
    cpu_info_t *info = cpu_get_info();

    if (info == NULL) {
        fprintf(stderr, "CPU query failed: %s\n", cpu_get_last_error());
        return 1;
    }

    printf("Model: %s\n", info->model);
    printf("Logical processors: %d\n", info->logical_processors);

    cpu_free_info(info);
    return 0;
}
~~~

Compile:

~~~sh
make core
cc -std=c99 -Wall -Wextra -Wpedantic -Iinclude example.c -L. -lcpu -o example
./example
~~~

For operation-specific errors, prefer the `*_ex` APIs and read the [Diagnostic API](wiki/Diagnostic-API.md).

## Metric semantics

| Metric | Source | Important interpretation |
|---|---|---|
| CPU model and flags | `/proc/cpuinfo` | Values reflect what the kernel exposes. |
| Physical/logical topology | `/proc/cpuinfo`, `sysconf` | Unknown topology is not equivalent to zero cores. |
| Aggregate CPU usage | `/proc/stat` | Calculated from deltas; first sample establishes a baseline. |
| Temperature | Thermal sysfs or configured override | Optional and driver-dependent; not a calibration guarantee. |
| Current frequency | cpufreq sysfs with documented fallback | Not necessarily the base frequency or a per-core measurement. |
| Runnable processes | `/proc/loadavg` | Runnable count is not a full process inventory. |
| Process CPU usage | Process `stat` plus system CPU counters | Delta-based; first observation establishes a baseline; PID reuse is tracked with starttime. |
| Network and block I/O rates | `/proc/net/dev`, `/proc/diskstats` | Counter deltas over a sampling interval; scope follows the visible namespace. |

The library distinguishes valid values, baseline, unavailable metrics and errors. Sentinel values such as `-1.0f` are not measurements. Containerized observations describe the visible procfs/cgroup namespace and must not be assumed to represent the host.

## Engineering and documentation

- [Documentation index](doc/README.md)
- [Architecture and contracts](doc/arquitetura.md)
- [Open Source engineering comparison](doc/engineering-reference.md)
- [System telemetry roadmap](doc/system-telemetry-roadmap.md)
- [System telemetry C API](wiki/System-Telemetry-API.md)
- [Process inventory C API](wiki/Process-API.md)
- [System telemetry API design](doc/telemetry-api-design.md) — contracts, units and implementation decisions.
- [Functional requirements](doc/requerimentos.md)
- [Non-functional requirements](doc/requisitos-nao-funcionais.md)
- [Architecture decision records](doc/architecture-decision-records.md)
- [Hardware diagnostic trust model](doc/diagnostico-hardware.md)
- [Build and packaging](BUILD.md)
- [Local validation guide](VALIDATION.md)
- [QA and reporting guide](doc/qa-and-reporting.md)
- [CI/CD security model](doc/ci-cd-security.md)
- [C API](wiki/API.md)
- [Diagnostic API](wiki/Diagnostic-API.md)
- [FAQ](wiki/FAQ.md)
- [Changelog](CHANGELOG.md)
- [Release policy and automatic publication](RELEASING.md) — SemVer, Conventional Commits, exact-SHA validation gates and GitHub Releases.

## Security and privacy

Normal read operations should not require root. Do not run the monitor with elevated privileges without a concrete reason.

Values read from procfs/sysfs are observations supplied by the kernel and current execution environment. They do not cryptographically prove hardware, firmware or operating-system integrity. Containers and virtual machines can expose partial or virtualized views.

Process names, command lines, sensor paths and diagnostic output can disclose host details. Redact hostnames, identifiers, command arguments and unnecessary machine information before publishing logs or issue attachments. Report vulnerabilities using [SECURITY.md](SECURITY.md), not a public issue.

The process monitor never elevates privileges or executes a shell to perform process actions. Signal delivery, nice changes and CPU-affinity changes are checked against PID + starttime identity and remain subject to kernel permissions. On kernels without pidfd, the documented fallback retains a small race window.

## Container validation

The multi-stage `Containerfile` provides a reproducible test image and a non-root runtime image. The CI workflow validates Docker, Podman and a kind/Kubernetes Job.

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

# Kubernetes (requires an existing kind cluster and a locally loadable image)
kind load docker-image cpu-reader:test
kubectl apply -f deploy/kubernetes/validation-job.yaml
kubectl wait -n cpu-reader --for=condition=complete job/cpu-reader-validation --timeout=300s
kubectl logs -n cpu-reader job/cpu-reader-validation
~~~

The Kubernetes manifest is a non-privileged validation Job, not a production deployment or host-level monitor DaemonSet. It does not request host PID, host procfs, elevated capabilities or a service-account token. Containerized telemetry therefore describes the container's visible procfs/cgroup namespace, not necessarily the host.

## Validation

Run checks sequentially in one working tree; sanitizer and hardening targets may clean and rebuild artifacts.

~~~sh
make test
make htop
python3 tests/test_htop_smoke.py
make test-sanitize
make test-security
make test-portable
cppcheck --enable=warning,style,performance,portability --error-exitcode=1 --inline-suppr --std=c99 -Iinclude src tests examples bench
~~~

The PTY smoke test exercises tree mode, expand/collapse, thread view, extended columns, sorting and clean exit. It does not replace manual usability testing or dedicated process-parser fixtures.

CI results must be interpreted together with the commit SHA, workflow run, runner architecture, skipped steps and logs. A successful job is evidence only for the commands it actually executed. See the [support matrix](doc/support-matrix.md) and [QA guide](doc/qa-and-reporting.md).

## Repository layout

~~~text
include/             public C headers
src/                 library implementation
examples/            terminal and GTK frontends
tests/               functional, diagnostic, concurrency and smoke tests
bench/               informational benchmarks
packaging/           Debian package metadata
deploy/              container and Kubernetes validation assets
doc/                 architecture, requirements, roadmap and QA
wiki/                API, tutorials and troubleshooting
site/                static project website
.github/workflows/   CI, distribution, Pages, container and release automation
~~~

## License

CPU Reader is distributed under the [MIT License](LICENSE).
