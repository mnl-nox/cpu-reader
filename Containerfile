# syntax=docker/dockerfile:1
# One test image is used unchanged by Docker, Podman and the Kubernetes Job.
FROM debian:bookworm-slim AS test

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update \
    && apt-get install -y --no-install-recommends \
       build-essential gcc make libncurses-dev python3 cppcheck ca-certificates \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /workspace
COPY . .

RUN make clean \
    && make test \
    && make htop \
    && python3 tests/test_htop_smoke.py \
    && cppcheck --enable=warning,style,performance,portability \
       --error-exitcode=1 --inline-suppr --std=c99 \
       -Iinclude src tests examples bench

CMD ["sh", "-lc", "make test && make htop && python3 tests/test_htop_smoke.py && cppcheck --enable=warning,style,performance,portability --error-exitcode=1 --inline-suppr --std=c99 -Iinclude src tests examples bench"]

FROM debian:bookworm-slim AS runtime
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update \
    && apt-get install -y --no-install-recommends libncurses6 \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --system --uid 65532 --no-create-home --shell /usr/sbin/nologin cpureader
COPY --from=test /workspace/build/cpu-reader-htop /usr/local/bin/cpu-reader-htop
USER 65532:65532
ENTRYPOINT ["/usr/local/bin/cpu-reader-htop"]
