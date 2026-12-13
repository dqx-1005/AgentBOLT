# Docker 实验环境

镜像用于执行 BOLT 机器码回归、三个负载的输出一致性检查及 20 轮性能测量。完整环境和实验分析见 [项目 README](../../README.md)。

## 1. 镜像与导入

镜像归档 `agentbolt-final.tar.gz` 采用 `docker save` 格式并经 gzip 压缩，通过 GitHub Release 附件或网盘链接提供。

| 项目 | 配置 |
| --- | --- |
| 镜像标签 | `agentbolt-final:2026-12-09` |
| 平台 | `linux/amd64` |
| 工作目录 | `/agentbolt` |
| 默认入口 | `./scripts/final/run_all.sh` |
| 基础镜像 | `ubuntu:24.04` |

镜像包含原版和修改版 BOLT、llvm-objdump、FileCheck、三负载的三组二进制、回归输入 ELF、反分词词表、profiles 和实验脚本。

```bash
gzip -dc agentbolt-final.tar.gz | docker load
docker run --rm -e RUN_FULL=0 agentbolt-final:2026-12-09
```

`RUN_FULL=0` 执行回归测试及 9 次快速输出检查。回归预期删除 4 条指令，FileCheck 断言通过，各负载三组输出一致。

## 2. 完整测量

```bash
mkdir -p results-repro
docker run --rm -e PERF=0 \
  -v "$PWD/results-repro:/output" \
  agentbolt-final:2026-12-09 bash -lc \
  './scripts/final/run_all.sh && cp -a results/final/. /output/'
```

完整入口依次执行 BOLT 版本检查、回归测试、快速输出检查、正式参数输出预检、180 次计时及汇总。结果复制到宿主机 `results-repro/`。默认固定逻辑 CPU 2，可通过 `-e CPU=<编号>` 选择宿主机允许使用的逻辑 CPU。

`PERF=0` 选择仅耗时模式。计数器模式要求容器内提供与宿主内核匹配的 perf，并获得性能事件访问权限；入口根据 perf 可用性选择测量模式。计数器覆盖完整进程，内部循环计时对应 `elapsed_ms`，两者按各自统计范围分析。

## 3. 镜像构建

`Dockerfile` 将实验构建产物及运行材料封装为 Ubuntu 24.04 镜像。`prepare_docker_context.sh` 从完整实验工作目录生成构建上下文，输入包括 BOLT 工具链、原始负载和三组优化产物、回归 ELF、词表、profiles 及项目文档。

在保留完整实验构建布局的工作目录中执行：

```bash
bash scripts/final/prepare_docker_context.sh
docker build -t agentbolt-final:2026-12-09 build/docker_context
```

上下文生成脚本重新创建 `build/docker_context/`，随后 Docker 根据该目录构建镜像。运行现有实验环境使用第 1 节的镜像导入命令。
