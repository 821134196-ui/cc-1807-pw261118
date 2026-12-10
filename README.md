# 地下瞬态导热求解与断点续算（C++20，Windows）

纯 C++20 实现的一维两层土柱瞬态导热求解器，含脉冲热源传播、严格的能量
台账、原子化断点续算，以及可重复的本地验证用例。仅依赖本机已安装的
Visual Studio 2022 Build Tools（cl.exe）与 Python 3，不使用任何第三方库、
Docker 或 WSL。

## 1. 物理设定（随项目给出，见 `inputs/`）

一维土柱长 `L = 3 m`，两层介质，层界面固定在 `L/3 = 1 m` 处（网格保证
`N % 3 == 0`，界面与网格面 N/3 重合）。

| 层 | k [W/(m·K)] | rho [kg/m³] | cp [J/(kg·K)] | 位置 |
|----|-------------|-------------|---------------|------|
| 1（左，粉壤） | 1.4 | 1600 | 900  | [0, 1 m] |
| 2（右，黏土） | 0.9 | 1800 | 1000 | [1 m, 3 m] |

两个工况：

1. **收敛工况（`inputs/convergence_n{150,300,600,1200}.in`）**：均质土柱
   （两层参数相同）、两端零温 Dirichlet、初值 `T = sin(8πx/L)`，有解析解
   `T = sin(8πx/L)·exp(-α(8π/L)²t)`，用于测空间收敛阶。
2. **矩形脉冲工况（`inputs/pulse_base.in` N=300；`inputs/pulse_fine.in`
   N=1200）**：零初值；左端面在 `[0, 43200 s)` 注入 `45 W/m²` 的矩形热脉冲
   （半日后关闭，之后端面绝热），右端全程零温 Dirichlet；界面处通量连续、
   调和平均导热系数。细网格用完全相同的材料、边界与脉冲时序，作为独立
   参考。

## 2. 数值方法

- **fv2（脉冲工况，`scheme = fv2`）**：单元中心守恒型有限体积，内部界面
  （含层界面）二阶中心梯度，层界面导热系数取调和平均 `2k1k2/(k1+k2)`，
  离散更新严格望远镜抵消，能量守恒到舍入误差。
- **fd4（收敛工况，`scheme = fd4`）**：标准四阶五点中心 Laplacian，
  Dirichlet 端用六阶精度幽灵单元重构封闭（仅允许均质、双 Dirichlet）。
- 时间积分：经典 RK4；步长 `dt = cfl·h²/αmax`，`cfl = 0.25`（稳定上限
  0.52），并把 `t_end` 对齐为整数步。
- **热量台账（每单位截面积，J/m²）**：
  - `q_in`：矩形脉冲按步调度精确积分（与 RK 阶段采样、输出节奏解耦），
    Kahan 补偿求和；脉冲边缘对齐步界时，落在脉冲内的整步四个 RK 阶段同值，
    矩形强迫被精确积分，离散能量账 `E−E0 = q_in − q_out` 闭合到 ~1e-14。
  - `q_out`：Dirichlet 端的传导净出热，按 RK 阶段权重累加。
  - `E = Σ ρ_i cp_i h T_i`。
- 确定性：单线程、固定求值顺序；同一二进制与输入下续算结果与不中断运行
  逐位一致。

## 3. 断点续算语义

- 所有帧（`frames/f_XXXXXX.frame`）、快照（`recovery/s_XXXXXX.snap`）与
  `LATEST` 均为 **临时文件 + fsync + 原子改名**，不存在“半写覆盖好文件”。
- 每个二进制文件带 CRC32 与精确长度。半写/篡改文件在恢复扫描时被**拒绝并
  忽略**，续算只从已接受的完整快照开始；`--resume` 到坏快照直接以退出码
  3 终止，不会写入任何新数据。
- 快照绑定输入 deck 的 FNV-1a 哈希、N、dt、step，输入不一致即拒绝。
- 热量报表 `heat.csv` 为追加式，带“已接受最大步号”守卫，**绝不重记**；
  报表落后一帧时保留缺口继续追加，累计入热仍由快照内的权威累加器保证。
- 新恢复点写入时旧确认帧/快照保持原样可读，`LATEST` 原子指向最新点。

## 4. 目录结构

```
src/                 C++20 源码（common / deck / solver / io / main）
inputs/              造数脚本生成的 6 个输入 deck（文本 key = value）
scripts/gen_inputs.py    生成全部输入工况
scripts/make_fixtures.py 从一次本地中断运行截断/篡改得到全部故障工件
scripts/verify.py        独立读取二进制输出与报表，执行全部验收断言
build.bat            发布构建（cl /std:c++20 /O2 /MT /W4）
build_asan.bat       ASan 构建（/Zi /fsanitize=address，并复制运行时 DLL）
run_checks.bat       一键跑全部常规检查
run_checks_asan.bat  一键跑 ASan 半写输入检查
out/                 运行产物（帧、快照、heat.csv、metrics.json、日志，已忽略）
fixtures/            故障工件与续算目录（已忽略）
bin/                 可执行文件与目标文件（已忽略）
```

## 5. 构建与运行（cmd.exe，本机已验证）

```bat
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
build.bat
build_asan.bat
```

### 一键复跑全部验收

```bat
run_checks.bat        :: 构建、造数、收敛、粗细网格、中断、工件、续算、RSS、Python 核对
run_checks_asan.bat   :: ASan 下的截断 deck / 坏快照 / 截快照 / 半帧续算
```

### 单条命令示例

```bat
:: 不中断基准（300 单元）与独立细网格（1200 单元）
bin\heatsim.exe run --deck inputs\pulse_base.in --out out\pulse_base
bin\heatsim.exe run --deck inputs\pulse_fine.in --out out\pulse_fine

:: 在脉冲结束附近（step 1728，脉冲止于 1680）模拟中断，退出码 10
bin\heatsim.exe run --deck inputs\pulse_base.in --out out\interrupted --stop-after-steps 1728

:: 从已接受快照续算
bin\heatsim.exe run --deck inputs\pulse_base.in --out fixtures\resumed ^
    --resume fixtures\interrupted\recovery\s_001728.snap

:: 查看任意帧/快照，坏文件返回退出码 3
bin\heatsim.exe inspect fixtures\resumed\recovery\s_001728.snap

:: 百万单元内存体检
bin\heatsim.exe memcheck --cells 1000000 --steps 3
```

## 6. 输出文件格式

- 帧（64 字节头 + N×double）：魔数 `HTFRM001`、版本、N、step、t、载荷长度、
  CRC32（覆盖头前 48 字节与载荷）。
- 快照（96 字节头 + N×double）：魔数 `HTSNP001`、N、step、t、dt、q_in、
  q_out、E0、deck 哈希、载荷长度、CRC32。
- `heat.csv`：`step,time,q_in,q_out,energy,balance`，与帧同节奏，每行 fsync。
- 退出码：`0` 正常；`2` 输入 deck 错误/截断；`3` 快照损坏/截断/不匹配；
  `4` 文件系统错误；`10` 计划内中断（模拟崩溃点）。

## 7. 本机实测结果（`run_checks.bat` / `run_checks_asan.bat`）

| 验收项 | 阈值 | 实测 |
|--------|------|------|
| 空间收敛阶（L2 / Linf，150→1200） | ≥ 3 | 3.996 / 3.997 → 4.000 / 4.000 |
| 累计入热：粗网格 vs 独立细网格（脉冲后） | 相对误差 ≤ 0.2% | 0.000e+00（两网格均 1,944,000 J/m²） |
| 续算首帧及之后 18 帧 vs 不中断基准 | 一致 | 最大温差 0.000e+00 |
| 累计入热（续算 / 滞后报表续算） | 一致 | 相对差 0.000e+00，无重复行 |
| 半帧 / 篡改快照 / 截断快照 / 截断 deck | 拒绝 | 分别被忽略或退出 3 / 3 / 2 |
| 旧确认快照在新恢复点写入后 | 可读 | `s_001728.snap` 校验通过，`LATEST=s_003360.snap` |
| 百万单元常规构建峰值 RSS | ≤ 128 MiB | 65.08 MiB |
| 半写输入 AddressSanitizer | 无越界/泄漏报告 | 4 个用例全部干净通过 |

## 8. 工具链说明

- 已用：MSVC `19.44`（含 ASan 运行库，ASan 检查**已实际运行**）、Python 3.12。
- 本机无 cmake，也未安装 Docker/WSL；本项目不需要它们，未临时安装任何工具。
