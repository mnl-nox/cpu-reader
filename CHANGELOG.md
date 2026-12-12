# Changelog - CPU Reader

## [Unreleased]

### Added
- Updated the public website FAQ to match the implemented process tree, thread view, sorting, filtering and process-control features; added direct navigation to Releases and release policy.
- Documented the current fail-closed release pipeline, exact-SHA validation gates, Conventional Commit version bumps and same-workflow GitHub Release publication.
- Added Docker/Podman-compatible multi-stage Containerfile with a reproducible test image and a non-root runtime image.
- Added a least-privilege Kubernetes validation Job and CI workflow that runs functional, PTY and static-analysis gates through Docker, Podman and kind.
- Added hierarchical process-tree view with expand/collapse, thread-view toggle, extended process columns, six sort keys, confirmed signal selection, nice adjustment and CPU-affinity controls to the ncurses process monitor.
- Preserved the selected process across refreshes using PID + starttime identity.
- Updated the root README and documentation index to reflect the current beta feature set, container validation and API limitations.
- Reworked the QA/reporting guide to include process API safety contracts, container validation, exact-SHA evidence and current project status.

### Fixed
- Declared the procfs task directory iterator as a pointer to const to satisfy Cppcheck.
- Revalidated PID + starttime after opening a pidfd and before sending a signal, closing the PID-reuse window between the initial check and pidfd acquisition.
- Corrected malformed newline escapes in the technical documentation index and removed stale statements that described implemented telemetry/process capabilities as merely planned.

### Added
- Introduced the beta process inventory API in `cpu_process.h` with PID + starttime identity, process CPU/memory metrics, UID/state/PPID/nice/thread count, and guarded signal/nice/affinity operations.
- Added deterministic process fixtures for comm parsing, cmdline, UID, memory, CPU deltas, PID reuse and stale-identity action rejection.

### Changed
- Migrated the ncurses process table from its private `/proc` parser to the public process API. The current Unreleased section records the subsequently delivered process tree, thread view and interactive controls.

### Added
- Added an experimental, additive C API for per-logical-CPU utilization, per-CPU cpufreq when exported, CPU/package thermal observation, RAM/swap, PSI, load average and runnable task counts, per-interface RX/TX counters and rates, and per-block-device read/write counters and rates.
- Added deterministic procfs fixture tests for sparse logical CPU IDs, CPU deltas, load average/runnable counts, memory/swap, PSI, network and block-device counters.
- Integrated the telemetry API into the ncurses process monitor and GTK4 dashboard for CPU, memory, swap, temperature, PSI, network and block I/O.

### Limitations under active development
- System telemetry API currently uses fixed-capacity caller-owned snapshot/context structures. The API and structures remain beta and are not a stable ABI yet; fixed-capacity arrays and caller-owned context layouts may be revised before 1.0.

### Added
- Added a PTY smoke test for the interactive ncurses process monitor.
- Added Open Source engineering comparisons and a CI/CD security threat model.
- Added weekly Dependabot updates for GitHub Actions dependencies.

### Changed
- Reworked the project README and minimal static website with the existing logo, project badges, feature status and technical documentation links.
- Expanded CI to compile the ncurses monitor with GCC/Clang and ARM64, run a pseudo-terminal smoke test, and include the monitor in distribution audits.
- Pinned GitHub Actions dependencies to verified full commit SHAs and restricted Pages deployment to pushes on main.
- Hardened process sampling against PID reuse with PID/starttime identity and a bounded cache; sanitized terminal output from process names and arguments.
- Documented the experimental process monitor's architecture, limitations and validation requirements.

### Documentation
- Rewrote the root README as a professional project entry point with scope, quick start, API example, metric semantics, security notes and links to detailed documentation.
- Expanded the FAQ into a comprehensive Q&A covering installation, metric interpretation, API ownership, concurrency, security and project roadmap.
- Added a QA and reporting guide with validation layers, evidence rules, report template and release-blocking criteria.
- Repaired the technical documentation index and aligned the wiki landing page and C API reference with the implemented beta scope.

### Added
- Additive per-metric diagnostic report API in `include/cpu_diagnostics.h` without changing legacy public structure layouts.
- Diagnostic statuses distinguish valid values, unavailable sensors, errors and CPU-usage baseline samples.
- Selected thermal source path and sensor type, deterministic package-sensor priority, and telemetry plausibility checks.
- Concurrent sampling contract tests for independent usage contexts and thread-local legacy errors.
- Installable static library, public headers and pkg-config metadata in the Debian package.
- Hardware diagnostic trust/limitations guide and public diagnostic API reference.

### Changed
- Standard make test now includes diagnostic report, telemetry-boundary and concurrency tests.
- Debian package validation compiles and runs an external consumer against the installed library.
- Build, architecture, API, support-matrix and release documentation aligned with implemented contracts.

### Removed
- Tracked generated library binary libcpu.a; the build recreates it locally.
- Redundant legacy software requirements specification consolidated into functional and non-functional requirements.

## [v1.0.0-beta.1] - 2026-10-04

### Added
- Portable C validation target for architectures without x86_64 assembly
- Explicit Beta compatibility matrix for Linux x86_64, arm64 and armv7

### Changed
- Made ncurses optional for building and testing the core library
- Updated build, validation and API documentation for Beta usage

## [v0.1.1] - 2026-09-04

### Fixed
- Remove all emoji characters from documentation files for better compatibility and accessibility
- Fix spacing issues in markdown after emoji removal
- Improve document readability with clean formatting

### Improved
- Cleaned up BUILD.md documentation
- Cleaned up VALIDATION.md documentation
- Cleaned up PROGRESS.md documentation
- Cleaned up README.md documentation
- Cleaned up all doc/ subdirectory markdown files:
  - doc/CONSOLIDACAO-VALIDACAO.md
  - doc/README.md
  - doc/architecture-decision-records.md
  - doc/requisitos-funcionais.md
  - doc/requisitos-nao-funcionais.md
  - doc/roadmap-evolucao-semana.md
  - doc/software-requirements-specification.md

### Documentation
- Maintained all 24 requirements (12 RF + 12 RNF)
- Maintained all 13 ADRs (Architecture Decision Records)
- Maintained all 14 UML diagrams
- Maintained 8-week roadmap
- Maintained validation report for all requirements

### Status
- All 12 Functional Requirements (RF-001 to RF-012): VALIDATED
- 10/12 Non-Functional Requirements: VALIDATED
- Compilation: 0 warnings
- Tests: 100% passing
- Code quality: Maintained

## [v0.1.0] - 2026-09-04

### Added
- Initial consolidation of CPU Reader project documentation
- 11 comprehensive documentation files:
  - Requirements specification (functional and non-functional)
  - Architecture decision records (13 formalized)
  - Software requirements specification
  - Design document
  - UML diagrams
  - 8-week evolution roadmap
  - Build instructions
  - Validation report
  - Progress tracking

- 24 requirements documented:
  - 12 Functional Requirements (RF-001 to RF-012)
  - 12 Non-Functional Requirements (RNF-001 to RNF-012)
  - 3 Future Requirements (RF-013 to RF-015)

- 13 Architecture Decision Records:
  - ADR-0001 to ADR-0013 (accepted and proposed)

- 14 UML Diagrams:
  - Class diagrams
  - Component diagrams
  - Sequence diagrams
  - State diagrams
  - Flow diagrams
  - Call graphs
  - Dependency hierarchies

- Build and validation tools:
  - Comprehensive build guide (BUILD.md)
  - Detailed validation report (VALIDATION.md)
  - Progress tracking (PROGRESS.md)

### Verified
- 12/12 Functional Requirements: VALIDATED
- 10/12 Non-Functional Requirements: VALIDATED (2 pending for Week 2)
- C99 compilation: 0 warnings
- Unit tests: 100% passing
- Monitor application: Working

---

## Release Notes

### v0.1.1 Highlights
- Maintained all technical content and specifications
- Ready for Week 2 validation phase (sanitizers and multi-platform testing)

### v0.1.0 Highlights
- Complete documentation consolidation
- Requirements formally specified
- Architectural decisions documented
- UML diagrams for all perspectives
- Evolution roadmap with implementation tasks

---

## Schedule

- Semana 1 (2026-09-04): Documentation consolidation - COMPLETE
- Semana 2 (2026-09-11): Validation and testing (sanitizers, multi-platform)
- Semana 3 (2026-09-16): CI/CD setup
- Semana 4+ (2026-09-23): Features and releases

---

## Contributors

- Documentation: Project contributors
- Implementation: Project contributors
- Validation: Ongoing

---

## Next Steps

1. Continue beta stabilization of the telemetry and process APIs.
2. Close the documented htop-parity gaps only when implemented and tested.
3. Preserve exact-SHA CI, distribution and container gates for stable releases.
