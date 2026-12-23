# 单元测试架构设计

> 本文档是单元测试的**设计文档**：静态库 + Mock 架构与目录结构（§1）、可测试性设计（§2）、
> Debug 口径（§3），也就是"为什么这么设计"，另附目录布局这份导航清单。

---

## 1. 架构总览（静态库 + Mock 层）

### 1.1 组成

测试框架采用 **静态库 + Mock 层** 架构：

```
jianghu_core.lib (静态库)
├── src/ 全部 .cpp (仅排除 main.cpp 与 db/Sql.cpp)
│    + 3rd/sqlite/sqlite3.c
│
├──→ jianghu.exe (服务器)
│    + main.cpp + db/Sql.cpp + jianghu_core.lib
│
└──→ tests.exe (测试)
     + mock_net.cpp (仅测试开关；Message.cpp 直接编译进库，不 mock)
     + mock_db.cpp (替代 db/Sql.cpp，并补 main.cpp 的 g_ini_data)
     + mock_game.cpp (空壳占位，无 mock 函数)
     + mock_itemmgr.cpp (替代物品管理器)
     + test_*.cpp (测试用例)
```

- **静态库**：仓库根的 `jianghu_core.vcxproj` 编译所有核心代码为 `jianghu_core.lib`
- **Mock 层**：`tests/unit/mock/` 下的 .cpp 通过链接时替换，为被排除出库的源码与外部依赖提供假实现
- **真实 Lua**：测试链接真实的 `lua55.lib`，Lua 引擎可正常初始化和执行脚本

### 1.2 Mock 替代关系

| Mock 文件 | 替代的服务器文件 | 主要 mock 函数 |
|---|---|---|
| `mock_net.cpp` | 无（`net/Message.cpp` 直接编译进库，不 mock） | `g_test_suppress_output`（抑制测试输出） |
| `mock_db.cpp` | `db/Sql.cpp` + `main.cpp`（`g_ini_data` 定义处） | `get_db_type`, `init_sql_server`, `restore_data_table`, `verify_user`, `ensure_wizard_accounts`, `disconnect_sql_server`, `g_ini_data` |
| `mock_game.cpp` | 无（空壳占位） | — |
| `mock_itemmgr.cpp` | 物品管理器 | `load_item`, `load_fb`, `find_item`, `item_release`, `remove_item`, `random_vendor` |
| `mock_database.h` | `IDatabase` | `MockDatabase`, `ThrowingDatabase` |

由 `jianghu_core.lib` 提供真实实现、**不是** mock 的函数：`db_save_object`/`db_load_object`（`db/SqlContainer.cpp`）、`db_verify_password`（`db/SqlAccount.cpp`）、`CCreateDump`（`util/CreateDump.cpp`）、`find_online`（`net/Login.cpp`）。

### 1.3 目录结构

```
tests/
├── integration/                 # 集成测试（E2E，见 integration-test.md §1.2）
├── Debug/                       # 手动 Debug|Win32 构建的产物目录
├── test_tmp_dir.h               # 测试临时目录路径（经 JIANGHU_TEST_TMP 消费）
└── unit/                        # 单元测试工程根
    ├── tests.vcxproj            # 引擎测试工程（唯一引擎测试入口）
    ├── packages.config          # NuGet 包配置（Google Test）
    ├── pch.h / pch.cpp          # 预编译头（gtest/gtest.h）
    ├── mock/                    # Mock 层（链接时替换）
    │   ├── mock_net.cpp         # 仅测试开关 g_test_suppress_output
    │   ├── mock_db.cpp          # 替代被排除出库的 src/db/Sql.cpp；补 main.cpp 的 g_ini_data
    │   ├── mock_game.cpp        # 空壳占位，当前无 mock 函数
    │   ├── mock_itemmgr.cpp/.h  # CMockItemMgr：物品管理器假实现
    │   └── mock_database.h      # MockDatabase / ThrowingDatabase（IDatabase 假实现）
    ├── lua-tests/               # Lua 夹具脚本
    ├── test_config.ini          # 测试配置（相对仓库根读取：tests/unit/test_config.ini）
    ├── test_smoke.cpp           # 冒烟测试（验证框架链接正确）
    └── test_<功能名>.cpp        # 其他测试文件

cli/tests/                       # CLI 测试工程（jianghu_cli_tests.vcxproj）
```

构建输出按平台分开存放、互不覆盖：x64 落在仓库根的 `x64\<配置>\`（`run-unit-tests.ps1` 默认取
`x64\Release\tests.exe`）与 `bin\cli\x64\`；Win32 落在 `Release\` / `tests\Debug\` 与 `bin\cli\`。
两种架构的同名 `.lib`/`.exe` 不放同一位置，交替构建时后构建的产物不会覆盖先构建的。

---

## 2. 可测试性设计：自由函数为什么无法 Mock

**核心经验**：编译进 `jianghu_core.lib` 的自由函数无法 Mock——需要外部依赖（DB/网络/文件）的自由函数，必须先重构为接口方法；纯计算的自由函数可直接测试，无需类化。

**为什么自由函数无法 Mock：**

1. **链接器不支持替换**：静态库符号在链接时解析，测试代码调用 `load_item()` 时已绑定到库内实现，无法在链接时替换为 mock。
2. **同名符号覆盖不可行**：在 mock 中定义同名 `load_item()` 会报 `LNK2005: already defined`——该编译单元中其他被引用的符号（`find_item` 等）会把整个 .obj 拉入，造成重复定义。
3. **排除编译单元是错误方向**：把生产 .cpp 从库中排除、在测试工程里单独编译，改变了编译连接关系，测的不是同一份代码（单元测试规范因此禁止该做法）。

**方案：接口 + 全局指针依赖注入**

```
重构前:  CContainer* obj = load_item("sword");   // 自由函数，编译进 .lib，无法替换

重构后:  class IItemMgr { virtual CContainer* load_item(...) = 0; };  // 接口（生产头文件）
         class CItemMgr : public IItemMgr { ... };                     // 生产实现，编译进 .lib
         class CMockItemMgr : public IItemMgr { ... };                 // 测试 Mock，编译进 tests 工程
         extern IItemMgr* g_ItemMgr;                                   // 全局指针
         调用方: g_ItemMgr->load_item("sword");                // 测试注入 &mock
```

用全局指针而不是构造函数注入：本引擎是大型遗留代码库，类之间耦合紧密，全局指针是侵入性最小的方案。

---

## 3. Debug 口径：Debug 与 Release 不是同一个被测对象

Debug 与 Release 不是同一个被测对象。Debug 的栈填充区与调试堆会暂时掩盖越界写/未初始化内存，优化开关又会改变 UB 的表现；生产代码跑的是 Release。Debug 全绿只证明 Debug 没问题，不证明生产没问题。

因此 Debug 版测试程序被硬门禁封死：`TestConfigGate.DebugBuildIsNotAcceptance` 无条件
失败，Debug 版无论怎么跑都在结果里报红——本节即该门禁的理由。

**Release-only 的依据**：生产服务器以 `Release|x64`（`/MT`、`NDEBUG`、`/O2`）构建，
覆盖率也直接在 Release 上采集（Release 带 PDB，OpenCppCoverage 行映射正常）——
`run-unit-tests.ps1` 从头到尾只有 Release 一个配置，测试与生产跑的是同一套构建口径。

---

## 4. 执行模型：套件分片并行与按构造隔离

**目标**：单测规模增长后，串行执行的墙钟时间成为主要成本。`run-unit-tests.ps1` 把引擎测试按套件装箱成 N 个分片，与 CLI 测试一路并行执行；同一批用例只是进程边界不同，因此结果口径不变。覆盖率按两项标准验收——**单片轮对串行基线逐行一致**（管线本身不引入覆盖差异）、**报告口径 delta 为 0**（分片轮对串行基线）。

**分片数会影响覆盖率的原始数值**：由随机生成的属性（如兽龄）决定的分支走向取决于进程内 `rand()` 流状态，进程边界会改变流状态，少数依赖随机结果的行会随分片数互换——同一分片拓扑下多轮运行逐行完全确定，改变分片拓扑时原始行数有 ±数行的波动，幅度低于报告的 0.1pp 粒度，不计入 delta。结论：改变 `-Shards` 后看到原始覆盖 ±数行的波动属于预期，不是回归；等价性按单片逐行一致与报告口径 delta 两项标准判定。

**分片过程**：先用 `--gtest_list_tests` 发现套件与用例数，再用 LPT 贪心算法装箱（用例数降序、并列时按名称排序，结果与机器无关、可复现），每个分片生成一个 `--gtest_filter`。装箱所得用例数之和与发现总数做硬校验，空分片（filter 退化成「跑全部」）在启动前拦下。分片数由脚本 `param` 块的 `-Shards` 决定（0 表示自动取逻辑核数并封顶）。

**按构造隔离，而不是维护「哪些套件有冲突」的名单**：测试对仓库的一切读写都相对 CWD 解析——配置加载、脚本根夹具的改写与改名（条件与数据脚本测试）、`map.txt`、日志目录。这些共享的可变资源跨套件存在（同一个文件被不同套件读写），按套件切分不会消除冲突，两个套件落到不同分片就会互相干扰。因此每个分片拿到一棵**私有的完整工作目录树**（拷贝配置、脚本根、教材目录，外加独立的 `JIANGHU_TEST_TMP`），跨进程互相干扰在结构上不会发生，也无需维护冲突名单。代价是拷贝清单成为「测试可触碰的仓库面」的登记：测试新增对仓库相对路径的读写时，须同步加进脚本的分片拷贝清单。

**DLL 依赖**：`tests.exe` 静态导入 MySQL 客户端库，而 Windows 的 DLL 搜索序把 CWD 排在 PATH 之前——换工作目录后私有树里若没有该 DLL，进程会以 `0xC0000135` 直接启动失败；拷入的 DLL 架构还必须与被测平台一致，把 x86 版 DLL 放进 x64 进程会得到错误码 `193`（不是有效的 Win32 应用程序）。这就是分片工作目录必须按平台拷入对应 DLL 的依据。

**结果契约**：各分片的 gtest XML 是事实来源，逐片做三项校验——退出码、XML 中的失败数、执行数 == 发现数（filter 拼错、漏套件、进程崩溃都会在这里暴露）。任一分片不通过即整轮失败、不进入合并，并保留分片工作目录与逐片的 stdout/stderr 日志供排查。

**覆盖率合并契约**：各分片只导出二进制 `.cov`，最终报告由一趟合并通行证产出（多路 `--input_coverage` 取并集，child 进程是立即退出的空进程、不贡献覆盖数据）——与集测脚本的做法相同。合并通行证的 child 退出码不可靠（OCC 0.9.x 会重建出 cmd 报错的命令行，集测同样如此），因此**以产物为准**：先删除旧的 `coverage.xml`，合并后必须重新出现且行数非零，防止空报告污染 delta 历史。

**CLI 一路**：CLI 测试全部通过 `JIANGHU_TEST_TMP` 写临时目录，没有仓库相对路径依赖，因此作为独立一路与引擎分片同时运行、不参与装箱，工作目录保持仓库根。

## 5. Lua 脚本测试与覆盖率

**目标**：`lua-default` / `lua-sample` 是随引擎交付的脚本语料，与 C++ 一样需要可回归的测试与覆盖率闭环。方案是把 Lua 用例挂进既有 gtest 管线，而非另起一套 runner——分片、覆盖、delta 全部复用 C++ 侧既有设施。

**测试侧由桥接层与执行器组成**：`tests/unit/test_lua_unit.cpp` 发现 `tests/unit/lua-tests/test_*.lua`，经 `lib/lua_unit_runner.lua` 在引擎自己的 `lua_State` 里逐文件装载执行（与生产同一 GBK `require` 口径），LuaUnit 的失败与装载错误逐条转成 `ADD_FAILURE`。执行器只负责跑用例，覆盖率不归它采集。

**采集窗口横跨整个测试进程**（`test_lua_coverage.cpp` 的全局测试环境 + `lib/lua_coverage.lua`）：语料的首次执行常常发生在 Lua 单测之外——C++ 测试也会经 `load_script` / `require` 加载同一批 `lua-default` 脚本，且共享 `lua_State` 的 `package.loaded` 与脚本缓存跨用例存活，窗口开得晚就只会记录到「已经没有人执行」的空档。因此窗口挂在全局测试环境上，在任何测试之前打开、在任何测试之后关闭，而不是挂在某个用例上。

**chunkname 是文件路径**：`load_script` / `reload_script` 装载 chunk 时传磁盘路径，而不是复合 key（`data/login`）或裸名（`login`）。回溯据此定位文件，覆盖率据此把执行归因到具体的语料文件——两侧使用同一个字符串，这是按文件归因的前提。

**语料口径**：覆盖率分母取随引擎交付的全部脚本根（`lua-default` + `lua-sample`），按「交付了什么」来算。`tests/unit/lua-tests` 是测试夹具，不计入分母。

**配置组：一个套件一个世界，按并发路各带一份配置**。引擎只支持 2 个脚本根且写死为 `roots[2]`（`LuaEngine` / `LuaBind` / `LuaHook` / `LuaSyntaxChecker` / `GameInit`），而单测同时存在夹具、`lua-default`、`lua-sample` 三个世界，一份配置装不下。解决办法不是改引擎，而是利用既有的并发分片：`run-unit-tests.ps1` 声明各套件所属的配置组（`$ConfigGroupFile` / `$SampleSuites`），装箱时**先按组划分、组内再跑 LPT**，同一个分片只允许一个组，随后把该组的 ini 换进分片的 `test_config.ini`。两套配置分别是 `default+test` 与 `default+sample`——`default_script_root` 恒为 `lua-default`，只有 `script_root` 不同；样本由引擎作为根直接加载。

**分母随命中情况变化，因此合并时按行号集合取并集**：luacov 只把「未命中才排除」的行在真被命中时计入分母，单个采集面给出的分母只对它自己的命中成立。因此分片产出的是**行级明细**而不是每个文件的计数——计数在多个采集面之间无法合并（分母会随份数翻倍），行号集合才能取并集。明细分三种行：恒计入分母的行数 `N`（无论命中与否都进分母，只由文件内容决定，各采集面必然一致）、命中行 `H`（分子）、命中且属于「未命中才排除」的行 `C`。合并时合成 `分子 = |H|`、`分母 = N + |C|`，覆盖率恒 ≤ 100%。

**产物与门禁**：明细写在各分片私有的 `JIANGHU_TEST_TMP` 下，`run-unit-tests.ps1` 在删除分片工作目录前合并，产出 `coverage_history/lua-summary.csv`（历史 + delta）与 `coverage_history/lua-detail.csv`（逐文件）。`method` 列记录采集方式、配置与平台，delta 只与同一口径的上一条比较；负值标红但不判硬失败，与 C++ 侧 `summary.csv` 同一口径。报告缺失在正常管线中不可能发生（LuaUnitBridge 必然执行、采集窗口必然先于它打开），因此按硬错误处理并保留分片目录。
