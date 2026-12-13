/**
 * @file LuaSyntaxChecker.h
 * @brief Lua 脚本静态校验工具（--check-lua 模式）。
 */
//---------------------------------------------------------

#pragma once

#include <string>
#include <vector>

struct lua_State;

// 逐文件校验的可选项；传 nullptr 即全部取默认（无基线豁免）。
struct CheckLuaOptions {
    // 基线文件：其中列出的违规被豁免，只拦新增条目。nullptr = 不豁免。
    const char* baseline_path = nullptr;
    // 路径前缀（即 --dir 的目录）：用于把绝对路径折成相对路径写入基线，
    // 使基线不随机器/调用方式变化。nullptr = 原样使用传入路径。
    const char* path_prefix = nullptr;
    // 定义补充扫描根：跨文件定义（constants.lua 的图标常量、damage_msg.lua
    // 的全局函数等）不在待检集内时，单文件模式会把它们误报成"未绑定全局"。
    // 这里列出的目录只收集定义、不产违规；已扫描过的文件自动跳过。
    std::vector<std::string> definition_roots;
    // 钩子冒烟：在校验进程里真跑 item 的 create/do_use，把运行期错误
    // （钩子抛出的、被脚本自己 pcall 吞掉的、模块体的）记为违规。
    // **默认开**（`--no-smoke` 关）：检查的目的就是不让运行期错误出门。
    // 传入的 L 必须是引擎自己的状态，否则无从驱动对象（冒烟自行跳过）。
    bool smoke = true;
    // true = 把本次发现的全部违规写入基线文件（存量清理的引导手段）。
    // 该模式下违规本身不判失败；但语法错误、文件读不到、require 解析失败
    // 仍照常报 FAIL 并计入返回值——写基线不能把一棵语法写坏的树洗绿。
    bool write_baseline = false;
};

// Lua 语法校验主函数
// cmdLine: 原始命令行，格式:
//   --check-lua [--config <ini>] [--dir <path>]
//               [--baseline <file>] [--write-baseline] [--smoke]
//               <file.lua> ...
//
// 未指定 --config 时使用默认路径：
//   config.ini（仓库根的服务器配置）
//
// --dir <path>       : 递归扫描目录下所有 .lua 文件；目录不存在、或目录里
//                      一个 .lua 都没有，都按失败退出（不许假绿）
// --baseline <file>  : 指定豁免基线；缺省时取 <dir>/check_lua_baseline.txt
// --write-baseline   : 把发现的违规写入基线（违规不判失败；语法/require
// 错误仍失败）
//
// 校验内容（各道防线，详见 LuaSyntaxChecker.cpp 文件头）：
//   1. 语法          luaL_loadbuffer
//   2. require 闭包  字面量 require("...") 须能被 package.searchers[2] 解析
//   3. 未绑定全局    脚本读到的全局必须在 _G 或由某个脚本定义
//   4. 未绑定方法    x:foo() 的 foo 必须在对象元表、标准库，或由某个脚本定义；
//                    接收者是 self 时只认对象元表（self 是引擎压入的对象
//                    userdata，脚本表字段经 self:foo() 不可达）
//   5. call_out 目标 延迟函数须是发起脚本返回表的字段（docs/guide/call_out.md
//                    规则1），否则注册期按名查不到、回调挂不上
//   6. 钩子冒烟      （默认开，`--no-smoke` 关）六个类型根下每个脚本的模块体
//                    都真跑一遍，非库的 item 额外驱动 create/do_use：钩子抛错、
//                    被脚本自己 pcall 吞掉的错、模块体执行期错，一律记为违规
//   7. random 语义    引擎全局 random()（已废弃，0 基 [0, n-1]）与 math.random
//                    （1 基 [1, n]）混用：0 基下标取到 nil、实参含 '/' 抛
//                    "number has no integer representation"、math.random 单参
//                    0/负数、与字面量 0 比较恒真/恒假；教材根
//                    （lua-default / lua-sample）禁用裸 random()
//   8. 整型实参      绑定形参经 luaL_checkinteger 时，实参含 '/' 会产出无整数
//                    表示的 float（start_busy(skill / 50 + 2) 这类），运行期抛
//                    "number has no integer representation"；直接传入与先存
//                    局部再传入都判，string.format 的 %d 转换符同判
//   9. 模块表字段    字面量 require 绑定的局部调用模块没导出的字段 → 运行期
//                    "attempt to call a nil value (field 'x')"；与模块自己的
//                    导出面对账，导出面静态不可判的模块整道跳过
//   10. 返回表形状   走 load_script 的脚本与 command/ 模块必须返回 table：
//                    顶层没有 return、或顶层 return 出的是字面量/function
//                    字面量 → 运行期 "script must return a table" /
//                    "must return a module table"。按路径里的类型目录
//                    （npc/item/skill/room/condition/data/command）划受检范围，
//                    根脚本（damage_msg / constants / hooks / prelude）豁免
//   11. hook/rule 名白名单 脚本定义的 hooks.<name> 必须命中 C++ CLuaHookCall
//                    消费点、rules.<name> 必须命中 CLuaRuleCall 消费点（否则
//                    永不调用、静默失效）；裸调用 hooks.<name>( / rules.<name>(
//                    必须有脚本定义（否则运行期 nil 调用）
//   12. 死移除       remove_call_out("<name>") 的目标全语料无人注册 → 定时器
//                    从未被取消、回调照跑；检出裸标识符式动态注册即降级为 NOTE
//   13. 数据键解析   load("<kind>", "<name>") 的 name 必须解析得到实体脚本
//                    （口径同引擎 script_exists），否则运行期装载落空；name
//                    非字面量、kind 不在 room/item/npc/skill 之内时不判
//
// 返回: 0=全部通过, 1=有失败
int run_lua_checker(const char* cmdLine);

// 逐文件校验，打印逐文件结果与汇总，返回失败文件数。
// L 须为引擎状态；本函数会自持调用 lua_bind_init(L)（幂等），因为第 3、4 道
// 检测必须拿到绑定表才有判断依据，不依赖调用方是否已初始化。不改变引擎生命周期。
int check_lua_files(lua_State* L, const std::vector<std::string>& files,
                    const CheckLuaOptions* opts = nullptr);

// 根脚本（damage_msg / constants / hooks / prelude）由各自的加载器按路径
// 装载——prelude 还要拿到 __index 表作 chunk 实参——不走数据键的
// load_script 契约，按文件名判定。
bool is_root_script(const std::string& rel_path);
