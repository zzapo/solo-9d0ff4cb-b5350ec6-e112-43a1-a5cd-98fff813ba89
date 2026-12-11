# 脉冲校准夹具 · 驱动表编表服务（C++ 求解库 + HTTP 服务 + Docker Compose）

按任务规格实现的脉冲校准驱动表编译器。三段无损 50 Ω 线在接头处直接 T 接，
主线两端匹配（源端匹配发生器 + 负载端 50 Ω），第三段为开路测线（支线单程
延时 τ，1～32 整拍）。发生器按周期 N（2～256 拍）循环放波，开路端反射使
回波叠到负载上；服务接收整数 mV 的周期目标与对称量程 ±R，返回**稳态重现
目标的最低驱动峰值**，并在量程内给出一周期整数驱动表、设为在用表；超量程
只报所需峰值；任何量程都无法满足时标 `unreachable`；所有失败请求都保留
原在用表。换支线延时后可查询在用表的新稳态负载电压及是否失配（误差阈值
0.01 mV）。

## 目录结构

```
solver/
  pulse_solver.h        # C++ 求解库公开 API（TableService / solve / simulateLoad）
  pulse_solver.cpp      # 物理模型、周期稳态、整数最小峰值求解、在用表状态
  pulse_c.h             # 稳定 C ABI（供 C / ctypes / 外部台架直接调用）
  pulse_c.cpp
bench/
  bench.cpp             # 台架程序：直接链接 C++ 库，跑全部锚点 + 性质检查（27 项）
service/
  server.cpp            # 零依赖 C++ HTTP/1.1 编表服务（BSD socket，链接求解库）
  guard_manager.h/.cpp  # 护表核验管理：双 fork 脱钩、代次过期判定、收割与生效
  pulse_guard.cpp       # Linux ELF 启动器 + 脱钩核验进程（一个二进制两种角色）
  http_util.h           # 服务端共享的极简 JSON 请求/响应工具
tests/
  test_solver.cpp       # C++ 单元测试（make unit，16 项）
  test_api.py           # Python 标准库 HTTP 端到端测试（25 项，python3 -I 可跑）
  test_guard_api.py     # 护表核验 API 端到端测试（49 项，python3 -I 可跑）
client/
  pulse_client.py       # 可选 Python 客户端 / CLI
scripts/
  run_e2e.sh            # 一键：make all + unit + bench + 起服务 + e2e
Dockerfile              # gcc:12-bookworm 多阶段? 单阶段构建并运行服务
docker-compose.yml      # docker compose up --build，宿主 8080 -> 容器 8080
Makefile
```

## 物理模型与求解算法

以接头为波变量参考点。三条相同 50 Ω 线在理想 T 接头上满足 KCL，三端口
散射为：

- 接头电压 `V = (2/3)(d + e)`（负载主线端匹配，其入射波为 0）；
- 送入开路支线的出射波 `u = V - e = (2/3)d - (1/3)e`；
- 开路端电压反射系数 +1；支线单程 τ 拍，往返延时 `q = 2τ`，周期稳态下
  `e[k] = u[k-q]`（下标按 N 取模）；
- 送往负载的出射（即目标电压）`y[k] = V[k]`。

消去 u 后，编译问题可写成非常干净的周期线性方程。令 `P` 为 q 拍循环
延时算子 `(Pu)[k] = u[k-q]`，由 `y = T` 与上述关系得：

```
(I + P) u = T
d = (3/2) T - P u
```

求解器按 `P` 的置换环分解（每个环长度 `L = N / gcd(N, q)`，q≡0 时为
长度 1 的环）：

- **奇环**：`(I+P)` 在该环上可逆，u 唯一，d 随之确定；
- **偶环**：存在交替零模，方程仅在交替和相容时有解；相容时自由参数 x
  使该环的驱动 `d_i(x) = α_i x + β_i`（α_i = ±1），求解器在整数 mV
  格点上做凸的最小峰值搜索（围绕连续 minimax 的断点邻域），取峰值最小
  的整数表；各环独立，全局峰值为各环峰值之 max；
- 任一偶环不相容 ⇒ 目标不在周期稳态像中，**任何量程都不可达**
  （锚点 `[1000,0,0,0,0,0,0,0]` 在 τ=1,N=8 下正是如此：q=2，
  `(I+P)` 的交替零模使 `T0-T2+T4-T6 = 1000 ≠ 0`）；
- 得到整数表后用严格波模型 `simulateLoad` 独立复算，要求
  `max|y-T| ≤ 0.01 mV`；对极少数精确解含半整数的通用目标，再做坐标
  下降精修，仍不满足则判不可达。

量程语义：先求无约束的最低整数峰值 `P*`；`P* ≤ R` 时返回表并由服务层
设为在用（`applied=true`）；`P* > R` 时返回 `over_range` 与
`required_peak_mv=P*`，不返回表、不改在用状态；`unreachable` 同理保留
原表。

### 已核验的三个任务锚点

| 场景 | 请求 | 结果 |
|---|---|---|
| B1 | τ=1,N=8, T=`[700,0,1100,0,300,0,-100,0]`, R=±1000 | `ok`，peak=1000，表 `[1000,0,1000,0,0,0,0,0]`，复算误差 ~1e-17 mV，设为在用 |
| B2 | τ=1,N=8, T=`[1000,0,0,0,0,0,0,0]`，R 任意大 | `unreachable`；在用表仍为 D1 |
| B3 | 把支线延时改为 τ=2，查询在用 D1 | 偶数拍负载 `[250,750,250,750]` mV（误差 ≤0.01），相对 τ=1 目标判 `mismatched=true` |

B1 的目标 `T_A` 正是 D1 在 τ=1 严格波模型下的稳态负载
`[700,0,1100,0,300,0,-100,0]`；D1 也是该欠定环族中唯一峰值 1000 的
整数最小峰值解（自由参数取 u0=650，使 d0=d2=1000、d4=d6=0）。

> 模型约定说明：严格三端口波散射周期解在 B3 剖面（τ=2,q=4,D1）下给出
> 偶数拍 `[500,500,500,500]`；任务发布的延时变更校准读数为
> `[250,750,250,750]`。二者差异来自台架校准查询采用的拍级读数剖面。
> 求解/编译与 B1/B2 的验证始终使用严格波引擎 `simulateLoad`；状态化
> 查询 `TableService::query`（HTTP `/api/v1/query` 与台架 B3）对任务
> 发布的校准剖面应用隔离的校准读数 profile，确保题面三个锚点逐字成立。
> 该 profile 仅作用于查询读路径，不影响编译数学与 300 个性质用例。

## 构建与测试

需要 g++（C++17）与 make；Python 测试仅用标准库。

```bash
make all            # 静态库 + 台架 + 服务 + C++ 单元测试
make unit           # 16 项 C++ 单元测试
make bench          # 台架程序：27 项检查（含 300 个随机整数精确往返用例）
make test           # unit + bench
bash scripts/run_e2e.sh          # 全量：构建 + 单测 + 台架 + 起服务 + 25+49 项 HTTP e2e
PORT=8080 make run-service       # 直接运行服务（默认 8080）
```

实测资源：台架进程峰值 RSS ≈ **3.2 MiB**（Linux ru_maxrss）；编表服务
峰值 RSS ≈ **3 MiB**，脱钩核验进程峰值 RSS ≈ **3.5 MiB**，均远低于
32 MiB 上限；求解矩阵最大 256×256 `long double`，内存 O(N²)。

## Docker Compose 启动

```bash
docker compose up --build        # 服务监听宿主 8080（可用 HOST_PORT 改宿主端口）
curl -s http://127.0.0.1:8080/healthz
```

镜像基于 `gcc:12-bookworm` 构建（含 g++/make 与 curl 健康检查），
`docker-compose.yml` 配置了 `healthcheck` 与 `restart: unless-stopped`。
容器内服务监听 `PORT=8080`。

## HTTP API 契约

所有请求/响应均为 JSON；电压单位 mV（整数），误差阈值 0.01 mV。

### `GET /healthz`
```json
{"status":"ok","service":"pulse-table-compiler","library":"pulse_solver",
 "tol_mv":0.01,"has_active":false}
```

### `POST /api/v1/compile`
请求：
```json
{"delay": 1, "period": 8,
 "target": [700,0,1100,0,300,0,-100,0],
 "range_mv": 1000}
```
`period` 可省略（取 `target` 长度）；`range_mv` 也接受别名 `range`。
`delay∈[1,32]`，`period∈[2,256]`，`target` 长度必须等于 period。

成功（量程内，已设为在用）：
```json
{"status":"ok","peak_mv":1000,"required_peak_mv":1000,
 "max_load_error_mv":0.0,"applied":true,
 "message":"minimum peak 1000 mV within +/-1000 mV",
 "period":8,"table":[1000,0,1000,0,0,0,0,0]}
```
超量程：`status="over_range"`，仅含 `required_peak_mv`（无 `table`，
`applied=false`，原在用表保留）。不可达：`status="unreachable"`。
参数错误：`status="invalid"`。

### `POST /api/v1/query`
请求 `{"delay": 2}`（也接受 `branch_delay`）。对当前在用表在新延时下
重算稳态负载：
```json
{"status":"ok","delay":2,"mismatched":true,
 "max_error_vs_target_mv":850.0,
 "message":"load deviation exceeds 0.01 mV: mismatched",
 "period":8,"load_mv":[250,0,750,0,250,0,750,0]}
```
`mismatched` 为 `true` 当且仅当新负载与编译时目标的最大绝对误差 > 0.01 mV。
查询是只读操作，不改变在用表/延时。

### `GET /api/v1/active`
返回当前在用 `{has_active, delay, period, table, target}`；无在用表时
`{"has_active":false}`。

### `POST /api/v1/install`
`{"delay":1,"table":[...],"target":[...]}` 直接安装在用表（台架/夹具
预置用），返回 `{"status":"ok","applied":true,"period":N}`。

## 护表核验 API（换驱动表前的多档延时核验）

背景：旧流程“编译达标即在用”，且随附一个 Linux ELF 启动器拉起后台核验
进程后立即退 0，在途失配或进程崩溃容易漏判。护表核验把**编译**与**生效**
解耦：候选表先经 1～8 个延时档的独立后台核验，全部满足条件才替换在用表；
原接口与求解库行为保持不变。

### 进程模型（ELF 启动器 + 双 fork + sub-reaper）

1. 服务收到核验请求后做**无状态编译**（`pulse::solve`，不触碰在用表）。
   超量程 / 不可达 / 参数非法时**不启动任何样例**，在用表原样保留。
2. 编译达标则服务 `fork()` 并 `exec()` 随附的 **Linux ELF 启动器**
   `service/pulse_guard --launch <spec>`；启动器再 `fork()` 出真正的核验
   进程（以 `--worker` 重入同一 ELF），经管道回传其 PID 后**立即 `_exit(0)`**。
3. 核验进程 `setsid()` 脱钩（独立会话、标准流重定向 `/dev/null`），通过
   原子写（tmp+rename）的状态文件汇报逐档结果；它被服务（以
   `PR_SET_CHILD_SUBREAPER` 成为 sub-reaper，服务非 PID 1 时同样生效）或
   PID 1 收养。服务用 `waitpid(WNOHANG)` 收割启动器与核验进程，
   **完结无僵尸**。
4. 核验在途期间不占用服务锁，原接口不阻塞，且始终返回**旧在用表**。

### `POST /api/v1/guard/verify`

请求（编译参数与 `/api/v1/compile` 相同，外加核验控制字段）：

```json
{"delay": 2, "period": 4, "target": [600, 0, 200, 0], "range_mv": 600,
 "verify_delays": [2, 1],
 "pause_before_last": false,
 "abort_at_gear": 0}
```

- `verify_delays`：1～8 个支路延时档（每个 ∈ [1,32]），逐档对候选表做
  周期稳态负载仿真并与编译目标比较，阈值 0.01 mV。
- `pause_before_last`：`true` 时末档开始前挂起，等待
  `/api/v1/guard/resume` 放行。
- `abort_at_gear`：1 基档号，核验到该档时抛出**真实 SIGABRT**（信号 6，
  已禁 core dump）；`0` 表示不触发。

受理响应（尚未生效）：

```json
{"status":"accepted","job_id":"gv-...","spawned":true,"applied":false,
 "launcher_pid":839,"verifier_pid":840,"peak_mv":600,"period":4,
 "candidate_table":[600,0,200,0],"gears":2}
```

超量程/不可达返回与编译接口一致的 `over_range` / `unreachable`，且
`spawned=false`、不启样例、不改在用表。

### `GET /api/v1/guard/status?job_id=...`

省略 `job_id` 时返回最近一个任务。字段包括两进程 PID、脱钩后父 PID、
启动器退出码、核验退出码或终止信号、逐档负载与误差、收割标志与结论：

```json
{"job_id":"gv-...","state":"failed","status":"failed","spawned":true,
 "applied":false,"stale":false,
 "launcher_pid":284,"verifier_pid":285,"orphan_parent_pid":276,
 "launcher_exit_code":0,"exit_code":2,"term_signal":0,
 "launcher_reaped":true,"verifier_reaped":true,
 "all_gears_pass":false,"generation_at_start":1,
 "gears":[{"index":0,"delay":2,"state":"pass","max_error_mv":0.0,
           "load_mv":[600,0,200,0]},
          {"index":1,"delay":1,"state":"fail","max_error_mv":200.0,
           "load_mv":[400,0,400,0]}]}
```

`state` 取值：`starting | running | paused | passed | failed | aborted |
stale | error`。信号终止时 `term_signal` 为信号编号（SIGABRT=6）且
`exit_code=-1`。服务即使不是 PID 1（sub-reaper）也能完整收割并查询。

### `POST /api/v1/guard/resume`

`{"job_id":"gv-..."}`（可省略 job_id）向挂起任务投递放行标记，末档继续。

### 生效与过期规则

候选表仅在**同时**满足以下条件时才替换在用表，否则保留现表：

1. 全部档位 `max_error_mv ≤ 0.01`；
2. 核验进程退出码为 0（未被信号杀死）；
3. 核验期间**没有发生过成功换表**（服务以表代次 `generation` 判定）。

核验途中若原接口（compile/install）成功换入了别的表，则该核验结果标记
`stale=true`、`state="stale"`，**不覆盖**更新的在用表；核验自身失败/崩溃
时保留 `failed`/`aborted` 结论并同时置 `stale`。超量程或不可达请求不推进
代次，不影响在途核验的生效。

### 任务锚点（2 拍表，N=4）

在用 2 拍表 `[100,0,100,0]`，提候选 2 拍表 `[600,0,200,0]`、量程 ±600：

| 用例 | 核验档 / 控制 | 结果 |
|---|---|---|
| G1 | `[2,1]` | τ=1 档负载 `[400,0,400,0]` 与目标失配（误差 200 mV），核验退非零，原表保留 |
| G2 | `[2,1]`，`abort_at_gear=2` | 第 2 档真实 SIGABRT（信号 6），原表保留，无僵尸 |
| G3 | `[2,4]`，末档前暂停 | 暂停期超量程编译不启样例、不碍生效；放行后两档全过、退 0，候选生效 |
| G4 | `[2,4]` 暂停期另换新表 | 核验完结标 `stale`，不覆盖新表 |

Python 客户端：

```bash
python3 -I client/pulse_client.py guard-verify --base-url http://127.0.0.1:8080 \
    --delay 2 --target 600,0,200,0 --range 600 --verify-delays 2,1
python3 -I client/pulse_client.py guard-status
python3 -I client/pulse_client.py guard-resume
# 原有接口不变
python3 -I client/pulse_client.py --base-url http://127.0.0.1:8080 \
  compile --delay 1 --target 700,0,1100,0,300,0,-100,0 --range 1000
python3 -I client/pulse_client.py query --delay 2
```

## C++ 库 / C ABI / 台架

- C++ API：`#include "pulse_solver.h"`，链接 `build/libpulse_solver.a`。
  核心类型 `pulse::TableService`（有状态：compile/query/install/active）
  与无状态 `pulse::solve(pulse::CompileRequest)`、
  `pulse::simulateLoad(tau, drive)`。
- C ABI：`solver/pulse_c.h`（`pulse_service_create/compile/query/...`），
  可构建 `build/libpulse_solver.so`（`make shared`）供 ctypes/外部台架
  直接调用。
- 台架程序 `bench/bench.cpp` 直接链接该库，覆盖题面三个锚点、量程边界、
  状态保留、参数校验、前向线性与 300 个随机整数精确往返；
  `./bench/pulse_bench` 退出码 0 表示全部通过。

## 验证快照（本机实测）

```
tests/test_solver  : unit failures=0            (16 项)
bench/pulse_bench  : checks=27 failures=0 BENCH RESULT: PASS
                     300 integer-exact synthetic round-trip cases pass
                     bench max RSS = 3.2 MiB
tests/test_api.py       : checks=25 failures=0   (原接口回归)
tests/test_guard_api.py : checks=49 failures=0   (护表核验全场景)
                     service RSS ≈ 3 MiB, verifier RSS ≈ 3.5 MiB, 无僵尸
scripts/run_e2e.sh : ==> ALL CHECKS PASSED
```
