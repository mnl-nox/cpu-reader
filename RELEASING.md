# Release process

## Versioning

Use Semantic Versioning with a leading v:

- vMAJOR.MINOR.PATCH for stable releases.
- vMAJOR.MINOR.PATCH-alpha.N, -beta.N, or -rc.N for pre-releases.
- Increment MAJOR for incompatible public API changes, MINOR for backward-compatible features, and PATCH for backward-compatible fixes.

Do not move or overwrite an existing version tag. Every tag must point to the exact commit that was validated. Stable auto-versioning considers only tags matching vMAJOR.MINOR.PATCH; pre-release tags are excluded from stable bump calculations.

## Required checks

Before tagging a release, run locally:

~~~sh
make clean
make test
make htop
python3 tests/test_htop_smoke.py
make test-sanitize
make clean
make htop CFLAGS="-std=c99 -Wall -Wextra -Wpedantic -Iinclude -fsanitize=address,undefined -fno-omit-frame-pointer" LDFLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"
ASAN_OPTIONS=detect_leaks=1 python3 tests/test_htop_smoke.py
make test-security
cppcheck --enable=warning,style,performance,portability --error-exitcode=1 --inline-suppr --std=c99 -Iinclude src tests examples bench
~~~

The GitHub Actions release workflow repeats the functional tests, terminal PTY smoke test, core and monitor sanitizers, hardening build, and static analysis. The CI workflow also builds and installs the GTK4 Debian package and executes its consumer smoke tests. The distribution audit builds and smoke-tests the ncurses monitor on Ubuntu, Fedora and Alpine.

## Automatic stable version tags

The Create version tag workflow starts on each push to main, then waits for Continuous integration and Linux distribution audit to complete successfully for the exact same commit SHA. If either required workflow fails or times out, no tag is created.

Conventional commit subjects determine the bump:
- feat: creates a MINOR bump and resets PATCH to zero.
- fix:, bugfix: or refactor: creates a PATCH bump.
- docs:, ci:, test: and other non-versionable subjects do not create a tag.

The workflow creates an annotated stable tag and pushes it to origin. That tag triggers the Release workflow, which repeats functional tests, monitor PTY smoke test, sanitizers, hardening and static analysis. A GitHub Release is published only if the Release workflow succeeds.

Pre-release tags such as beta or rc remain manual operations. Create them only from a reviewed, validated commit, then verify the Release workflow before announcing them.

## Release procedure

1. Update version/status references and release notes when needed.
2. Ensure the change is reviewed and merged to main.
3. For conventional feature/fix commits, inspect the Create version tag workflow and verify the resulting tag points to the intended validated commit.
4. For a pre-release, create an annotated tag manually, for example:
   ~~~sh
   git tag -a v1.0.0-beta.2 -m "CPU Reader v1.0.0-beta.2"
   git push origin v1.0.0-beta.2
   ~~~
5. Confirm the Release workflow succeeds and inspect the generated GitHub Release notes.
6. If any required check fails, do not publish or advertise the version as validated. Fix the branch, rerun CI, and create a new version tag only after the correction is merged.

Do not create a release tag from an unreviewed feature branch. Tags are release artifacts, not a substitute for pull-request review.

A CI .deb artifact and a GitHub Pages website deployment are separate from a versioned software release. The website workflow deploys site/ from main when Pages is enabled.
