# AgentBOLT

> 26秋 华东师范大学数据科学与工程学院 系统优化 课程项目1

**LLVM BOLT 中冗余寄存器自复制的保守消除——以大语言模型反分词负载为例**

本项目在 LLVM BOLT 中实现 x86-64 冗余寄存器自复制消除，通过默认关闭的 `--eliminate-redundant-moves` 选项控制。实验采用原版 BOLT、修改版关闭选项和修改版开启选项三组配置，覆盖汇编微基准、llama.cpp 独立反分词负载和计算型负对照，每个负载测量 20 轮，共 180 次正式运行。

## 1. 优化设计

### 1.1 删除条件

优化位于 `Peepholes::runOnFunctions()`，根据操作数宽度与寄存器写入语义确定删除条件。

| 指令类型                                               | 处理规则                                       |
| ------------------------------------------------------ | ---------------------------------------------- |
| 8、16、64 位同寄存器自复制                             | 删除保持寄存器值和标志位的自复制               |
| 32 位同寄存器自复制                                    | 在证明对应 64 位寄存器的高 32 位已经为零时删除 |
| 证明遇到调用、返回、多前驱汇合点、循环或已识别的条件写 | 停止扫描，保留候选指令                         |

32 位证明沿当前基本块和唯一前驱链向前扫描，使用已访问集合终止循环。新增的 `mayWriteConditionally()` 接口覆盖 CMOV、CFCMOV、CMPXCHG、CMPCCXADD、RDRAND 和 RDSEED，用于区分条件写与无条件写。

实验基线为 LLVM main 提交 `24023f85cc3d0ec5404fcdb9a395db9169c85165`。相对该提交中已有的自复制识别接口及 FrameOptimizer 局部处理，本项目增加了面向普通指令流的消除功能，以及针对 32 位零扩展语义的删除证明。

### 1.2 功能启用

```bash
llvm-bolt input -o output -peepholes=none --eliminate-redundant-moves
```

该选项可独立于其他 peephole 优化启用。默认配置保留原有处理路径，开启后按上述规则处理候选指令。

优化收益取决于可删除指令的动态执行频率及删除后的代码布局。实验分别使用高频执行候选指令的汇编微基准、包含热点候选的反分词负载，以及静态删除数为零的计算负对照，观察功能在不同条件下的表现。

## 2. 实验环境

### 2.1 硬件与操作系统

| 项目     | 配置                           |
| -------- | ------------------------------ |
| 云主机   | 阿里云 `ecs.c9i.4xlarge`       |
| CPU      | Intel Xeon 6982P-C，16 vCPU    |
| 内存     | 30 GiB                         |
| 架构     | x86-64                         |
| 操作系统 | Ubuntu 24.04.5                 |
| 内核     | `6.8.0-151-generic`            |
| 测量绑核 | `taskset -c 2`，固定逻辑 CPU 2 |

### 2.2 软件与构建配置

| 组件           | 版本或配置                                                 |
| -------------- | ---------------------------------------------------------- |
| LLVM BOLT      | `24023f85cc3d0ec5404fcdb9a395db9169c85165`                 |
| llama.cpp      | `c09e86b49dcf6011ecbc23eca1395a17cf3db13f`                 |
| 编译器与链接器 | Ubuntu clang 18.1.3、LLD 18.1.3                            |
| LLVM 构建      | Release，BOLT 项目，X86 目标，`LLVM_ENABLE_ASSERTIONS=OFF` |
| llama.cpp 构建 | Release，静态库，`GGML_NATIVE=ON`；CUDA、Metal、BLAS 关闭  |
| CMake          | LLVM 配置使用 3.31.6；系统工具版本为 3.28.3                |
| Ninja          | 1.11.1                                                     |
| Python         | 3.12.3                                                     |
| perf           | 6.8.12                                                     |

完整配置记录见 [实验环境](environment/experiment.txt)。性能数据对应上述原生 x86-64 平台、固定输入和构建配置。

## 3. Docker 实验环境

### 3.1 镜像交付形式

实验环境以 Docker 镜像归档 `agentbolt-final.tar.gz` 提供，归档采用 `docker save` 格式并经 gzip 压缩。代码仓库及镜像归档通过 GitHub 链接或网盘链接交付；使用 GitHub 时，镜像归档可作为 Release 附件提供。

| 项目     | 配置                           |
| -------- | ------------------------------ |
| 镜像标签 | `agentbolt-final:2026-12-09`   |
| 平台     | `linux/amd64`                  |
| 工作目录 | `/agentbolt`                   |
| 默认入口 | `./scripts/final/run_all.sh`   |
| 运行条件 | Docker Engine、原生 x86-64 CPU |

镜像包含原版与修改版 `llvm-bolt`、`llvm-objdump`、FileCheck、三个负载的三组可执行文件、回归测试输入、反分词词表、profiles 和实验脚本。导入后可离线执行回归测试与性能测量。

下述命令使用 Linux/Bash。将镜像归档放在当前目录后导入：

```bash
gzip -dc agentbolt-final.tar.gz | docker load
docker image inspect agentbolt-final:2026-12-09 \
  --format '{{.Os}}/{{.Architecture}} {{.Config.WorkingDir}} {{json .Config.Cmd}}'
```

镜像信息应显示 `linux/amd64`、`/agentbolt` 和 `./scripts/final/run_all.sh`。

### 3.2 回归测试与快速运行

```bash
docker run --rm -e RUN_FULL=0 agentbolt-final:2026-12-09
```

入口先运行机器码回归测试，再对三个负载的三组配置进行 9 次输出一致性检查。回归覆盖可删除的 32 位自复制、需要保留的零扩展、条件写反例，以及 8、16、64 位自复制；测试合计删除 4 条指令，并通过 FileCheck 断言。快速运行以退出码 0 表示成功。

### 3.3 完整测量与结果保存

```bash
mkdir -p results-repro
docker run --rm -e PERF=0 \
  -v "$PWD/results-repro:/output" \
  agentbolt-final:2026-12-09 bash -lc \
  './scripts/final/run_all.sh && cp -a results/final/. /output/'
```

`PERF=0` 选择仅耗时测量。完整流程依次执行回归、9 次快速输出检查、9 次正式参数输出预检、180 次计时运行及统计汇总。结果复制到宿主机的 `results-repro/`；`/output` 用于导出结果，回归输入使用镜像内的原有路径。

测量默认固定逻辑 CPU 2。可通过 `-e CPU=<编号>` 指定宿主机允许使用的逻辑 CPU。

| 负载       | 正式参数                          |
| ---------- | --------------------------------- |
| 汇编微基准 | 200000000 次循环                  |
| 反分词     | 500000 次调用，1000 次预热        |
| 计算负对照 | `--iterations 25000 --warmup 100` |

### 3.4 硬件计数器

完整入口根据 perf 的可用性选择计数器测量或仅耗时测量。计数器模式要求运行环境提供与宿主内核匹配的 perf，并允许访问性能事件。事件集合为：

```text
cycles,instructions,branches,branch-misses,L1-icache-load-misses
```

在具有实验文件布局并已配置 perf 的 Linux 主机或容器内，执行以下命令采集硬件计数器并汇总结果：

```bash
perf stat -e cycles -- true
PERF=1 ./scripts/final/run_all.sh
```

入口在实验环境的 `results/final/` 中写入新测量记录；重测前应将原始记录另存到独立目录。

`elapsed_ms` 对应负载内部计时循环，硬件计数器覆盖完整进程。反分词的循环耗时包含反分词调用、输出比较与校验，初始化和预热在计时区间之外。仅耗时模式的计数器列为空。不同平台和不同批次的结果分别统计。

### 3.5 已有实验数据的统计复核

在仓库根目录执行：

```bash
python3 -I scripts/final/summarize.py
cat results/final/RESULTS_TABLE.md
```

脚本读取 `raw.csv`，生成 `summary.csv`、`paired.csv` 和 `RESULTS_TABLE.md`。每一轮内随机安排三组运行顺序；百分比先按轮配对计算，再取 20 轮均值。负值表示候选组的指标降低。

Docker 构建配置与运行参数见 [镜像说明](docker/final/README.md)。

## 4. BOLT 源码构建

构建环境使用 clang、LLD、Ninja 和 CMake 3.31.6。首先检出固定 LLVM 提交，构建并保存原版 BOLT，然后应用补丁构建修改版。

```bash
mkdir -p third_party
git clone --filter=blob:none https://github.com/llvm/llvm-project.git third_party/llvm-project
git -C third_party/llvm-project checkout 24023f85cc3d0ec5404fcdb9a395db9169c85165

cmake -S third_party/llvm-project/llvm -B build/llvm -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DLLVM_ENABLE_PROJECTS=bolt -DLLVM_TARGETS_TO_BUILD=X86 \
  -DLLVM_ENABLE_ASSERTIONS=OFF -DLLVM_USE_LINKER=lld
cmake --build build/llvm --target llvm-bolt bolt_rt llvm-objdump FileCheck -j8
cp build/llvm/bin/llvm-bolt build/llvm/bin/llvm-bolt.orig

git -C third_party/llvm-project apply --check ../../patches/redundant_move.patch
git -C third_party/llvm-project apply ../../patches/redundant_move.patch
cmake --build build/llvm --target llvm-bolt -j8
build/llvm/bin/llvm-bolt --help | grep eliminate-redundant-moves
```

负载分组脚本 `scripts/final/build_groups.sh` 使用原版和修改版 BOLT、原始负载可执行文件及其匹配的 profiles 生成三组二进制。镜像保存了实验所用的二进制与 profiles。重新编译负载时，应针对新二进制采集匹配的 profile，再进行分组优化。

三组统一使用以下公共参数，Optimized 组额外开启新选项：

```text
-reorder-blocks=ext-tsp -reorder-functions=hfsort
-split-functions -icf=1 -align-functions=64 -align-blocks=0
```

## 5. 实验结果

### 5.1 对照配置

| 组别      | BOLT 版本             | 新选项 |
| --------- | --------------------- | ------ |
| Baseline  | 原版 `llvm-bolt.orig` | —      |
| Disabled  | 修改版 `llvm-bolt`    | 关闭   |
| Optimized | 修改版 `llvm-bolt`    | 开启   |

### 5.2 性能与删除量

原实验主机上，Optimized 相对 Baseline 的 20 轮配对平均变化如下：

| 负载       | 静态删除/条 | 运行时间 | Cycles | 动态指令数 |      IPC | 分支未命中 |
| ---------- | ----------: | -------: | -----: | ---------: | -------: | ---------: |
| 汇编微基准 |           1 |   −1.03% | −1.01% |   −0.8066% |   +0.21% |     +0.07% |
| 反分词     |           9 |   −3.62% | −3.30% |   −0.0084% |   +3.40% |    −13.64% |
| 计算负对照 |           0 |   +0.02% | +0.01% |   −0.0002% | −0.0044% |     +0.23% |

汇编微基准中的目标指令执行 5000 万次，运行时间与动态指令数同步下降。反分词共删除 9 条指令，其中热点函数 1 条、该函数冷路径 2 条、加载与打印等路径 6 条；`.text` 从 201656 字节缩减至 201528 字节。该负载同时出现指令数量、分支未命中及运行时间变化，结果反映固定二进制与地址布局下的综合效果。

计算负对照的静态删除数为零，运行时间变化为 +0.02%，其 20 轮配对均值的区间覆盖零。三个负载的 180 次正式运行均正常退出，并保持各自输出一致。以上性能数字对应独立基准及固定输入，其中反分词实验衡量的是基于词表的独立反分词循环。

## 6. AI使用说明

项目使用Codex AI 编程助手辅助需求梳理、代码与脚本调试、实验数据整理及文字编辑。优化条件、反例检查、实验结果审阅和提交责任由作者承担。
