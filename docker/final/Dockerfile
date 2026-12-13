# AgentBOLT final image: patched llvm-bolt, three workloads, 20-round runner.
FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      python3 binutils util-linux ca-certificates file \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /agentbolt
COPY . /agentbolt
RUN chmod +x bin/* scripts/final/*.sh scripts/final/*.py

ENV CPU=2
CMD ["./scripts/final/run_all.sh"]
