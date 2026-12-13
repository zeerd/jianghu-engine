/** @file LuaSyntaxChecker.cpp
 *  @brief --check-lua 静态校验实现。
 *
 *  各道防线与静态违规检测，各自对应一次真实线上故障（都是先炸后发现 → 逐道
 *  前移到启动前）：
 *
 *  1. 语法          luaL_loadbuffer：括号/引号不匹配、关键字拼错。
 *  2. require 闭包  字面量 require("a.b") 指向不存在的模块（历史事故：
 *                   技能脚本引用了不存在的
 * skill.skill_utils，语法全绿、加载即炸）。
 *  3. 未绑定全局    data/card_core.lua 调 get_db_type()，引擎从未注册 →
 *                   登录期 login.on_login 抛
 *                   "attempt to call a nil value (global 'get_db_type')"。
 *  4. 未绑定方法    self:set_verbs(...) / self:Ready_PK() —— 对象元表里只有
 *                   set_beast_verbs / ready_pk，名字或大小写不符即取到 nil。
 *                   同型：Pay_Player 对 pay_player。点调用 x.method( 与冒号
 *                   调用 x:method( 同口径，只认接收者是不是链首。
 *                   接收者为 self 时口径更严：self 恒为引擎压入的对象
 *                   userdata，能取到的只有 jianghu_object 元表的键，脚本表
 *                   字段（function npc.foo）经 self:foo() 不可达——「某个
 *                   脚本里定义过」放行只会放走必炸的调用。
 *  5. call_out 目标 数据集 xy_tielao 系把延迟函数写成顶层裸 function（全局）、
 *                   hangzhou_lieyandao 的 do_time 同——名字不在发起脚本的返回
 *                   表里，注册期按名两处都查不到即 LOG_ERROR 拒绝，回调根本
 *                   挂不上。规则见 docs/guide/call_out.md（规则1：写成
 *                   模块名.名字）。
 *  6. 钩子冒烟      （默认开）静态只能证明"名字存在"，这道把引擎本来就会
 *                   做的调用真跑一遍：六个类型根下每个脚本的模块体，以及
 *                   item 的 create / do_use。钩子抛出的错误（引擎侧 pcall
 *                   吞掉只写日志）、被脚本自己的 pcall 吞掉的错误、模块体
 *                   执行期错误，一律记为违规。实现见 LuaSmokeCheck.cpp。
 *
 *  7. random 语义    全局 random()（已废弃，0 基 [0, n-1]，见 Random.cpp）与
 *                   math.random（1 基 [1, n]）混用：t[random(i)] 取到 nil、
 *                   random(mp / 2) 抛 "number has no integer representation"、
 *                   math.random(0) 回绕成全量域大整数。教材根（lua-default /
 *                   lua-sample）另禁用裸 random()，不留已废弃 API 的示范。
 *  8. 整型实参      绑定形参走 luaL_checkinteger 时，实参必须有整数表示：
 *                   start_busy(skill / 50 + 2)、add("mp", -mp / 2) 这类 '/'
 *                   产出 float，不被整除即抛 "number has no integer
 *                   representation"（数据集 lingboweibu 的线上故障）。直接
 *                   传入与先存局部再传入两条路径都判，string.format 的 %d
 *                   转换符同判；绑定清单与整型位置见 kIntegerArgSpecs。
 *  9. 模块表字段    字面量 require 绑定的局部调用模块没导出的字段，运行期抛
 *                   "attempt to call a nil value (field 'x')"（数据集
 *                   mingjiao_db 把 on_mj_special 写成全局函数，35 处
 *                   mj_db.on_mj_special(...) 全取到 nil）。与模块自己的导出
 *                   面对账，不看"语料里有没有人定义过这个名字"。
 *  10. 返回表形状   走 load_script 的脚本与 command/ 模块必须返回 table：
 *                   顶层没有 return，或顶层 return 出的是字面量/function
 *                   字面量，运行期分别报 "script must return a table" /
 *                   "must return a module table"（数据集 pub_monster 缺 return
 *                   一例；command/addcard 等 5 例返回 function）。块栈只判
 *                   「在不在 function 体内」，函数体内的 return 不算。
 *  11. hook/rule 名白名单 脚本定义的 hooks.<name> 必须是某个
 *                   CLuaHookCall("<name>") 的消费点、rules.<name> 必须是某个
 *                   CLuaRuleCall("<name>") 的消费点，否则引擎永不调用、静默
 *                   失效；脚本裸调用 hooks.<name>( / rules.<name>( 而全语料
 *                   无人定义，运行期 nil 调用。白名单手抄，由
 *                   HookWhitelist/ReconcileWithSource 与 src/ 对账。
 *  12. 死移除       remove_call_out("<name>") 的目标全语料无人注册 = 定时器
 *                   从未被取消过，回调照跑（拼错 / 注册改名）。注册名集合取
 *                   字面量 call_out；检出裸标识符式动态注册即整道降级为 NOTE，
 *                   因为那时名字可能就存在变量里、集合会缺项。按名注册只有
 *                   Lua 绑定 -> register_callout 一条路（还要求目标是脚本表里
 *                   已有的函数），CContainer::call_out(CALLOUTFUNC,…) 存的是
 *                   函数指针、没有名字，所以扫 Lua 语料即全集。
 *  13. 数据键解析   load("<kind>", "<name>") 的 name 解析不到实体脚本 = 运行期
 *                   装载落空。口径直接问引擎的 script_exists（内部即
 *                   m_script_map + 房间中文名映射），不在校验侧复刻路径规则。
 *
 *  第 3、4 道必须拿到"引擎到底绑了什么"才有判断依据，故本文件自持调用
 *  lua_bind_init()（幂等），不依赖调用方是否已初始化——历史上 check-lua 只跑
 *  CLuaEngine::init()，头注释宣称"完整绑定环境"却从未绑定，等于没有依据。
 *
 *  存量违规经基线文件豁免（只拦新增），避免一次性卡死验证链路。
 *
 *  已知盲区（工具是底线不是标准）：
 *   1. 动态 require（require(name)、require("a" .. b)）只记 NOTE 不判失败；
 *   2. locals 是全文件平面集合：任一处声明过同名 local，这个名字在本文件内
 *      就不再检查——局部与全局同名时会漏检（宁可漏、不可误报的取舍）；
 *      例外已补：`local X = { ... }` 构造器区间单独识别——X 当时还没有作用域，
 *      区间内的引用必然是全局读，无条件判违规。
 *   3. 方法消解只看"全语料有没有人定义过这个名字"，不校验目标对象上真的
 *      挂得到，跨对象同名会被放行。
 *   4. 防线5 只检 call_out 家族（call_out / call_out_combat / call_out_room）
 *      的**字面量**注册名（非字面量实参静态不可判，跳过）；remove_call_out 的
 *      配对与死移除不在本道。
 *   5. 防线7/8 的实参只判 float 除法 '/'：字面量浮点（random(2.5)）、'^'、由
 *      函数返回的 float 不判；'//' 与 math.floor(...)/math.modf(...) 内的 '/'
 *      视为整型。防线8 的局部变量追踪是文件平面的：同名局部、跨函数同名按
 *      宁可漏的口径跳过（与盲区2 同源的取舍）。
 *   6. 防线9 只跟踪字面量 require 直接绑定的局部：经字段保存的 require、
 *      m.sub.fn() 的 fn、以及 `m.sub` 这类非链首接收者追不到，不判；模块
 *      导出面静态不可判（动态键 / 元表 / 分支返回）时整模块不报——其中
 *      "整个模块没返回表"这一形态已由防线10 在受检范围内兜住。
 *      别名转发（local a = m）已收进绑定集：那里 a 就是同一张表。
 *   7. 防线10 只认静态可判的形状：顶层 return 出的是调用、括号包裹或其它
 *      表达式时无法确定类型，放行；顶层 return 藏在 if/else 分支里、而某些
 *      分支不返回时，控制流可达性不在本道。
 */

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <chrono>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "LuaSyntaxChecker.h"
#include "LuaSmokeCheck.h"
#include "LuaEngine.h"
#include "LuaBind.h"
#include "IniParser.h"

// --check-lua 参数解析辅助：查找下一个参数（跳过空白）
static const char* skip_arg(const char* p)
{
    while (*p && (*p == ' ' || *p == '\t')) ++p;
    return p;
}

// 提取一个参数值（到下一个空白或字符串结尾），并前移 p
static std::string extract_arg(const char*& p)
{
    if (*p == '"') {
        ++p;
        const char* start = p;
        while (*p && *p != '"') ++p;
        std::string out(start, p - start);
        if (*p == '"') ++p;
        return out;
    }
    const char* start = p;
    while (*p && *p != ' ' && *p != '\t') ++p;
    return std::string(start, p - start);
}

// 递归收集目录下所有 .lua 文件
static void collect_lua_files(const std::string& dir,
                              std::vector<std::string>& out)
{
    std::string pattern = dir + "\\*.lua";
    WIN32_FIND_DATAA fd;
    HANDLE hFind = FindFirstFileA(pattern.c_str(), &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                out.push_back(dir + "\\" + fd.cFileName);
            }
        } while (FindNextFileA(hFind, &fd));
        FindClose(hFind);
    }

    // 递归子目录
    std::string subPattern = dir + "\\*";
    hFind                  = FindFirstFileA(subPattern.c_str(), &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (strcmp(fd.cFileName, ".") != 0
                    && strcmp(fd.cFileName, "..") != 0) {
                    collect_lua_files(dir + "\\" + fd.cFileName, out);
                }
            }
        } while (FindNextFileA(hFind, &fd));
        FindClose(hFind);
    }
}

// LuaObjects.cpp：create_item 的 C++ 类型名单（声明放匿名命名空间之外，
// 否则会在这里新声明一个内部链接的同名函数，把全局那个遮蔽掉）
bool is_cpp_item_type(const std::string& item_name);

namespace {

// ======================== 词法 ========================

enum TokKind { LT_NAME, LT_STR, LT_NUM, LT_OP, LT_KW };

struct LexTok {
    TokKind kind = LT_NAME;
    std::string text;
    int line = 0;
};

// 源码经 load_file_as_gbk 统一为 GBK。GBK 双字节的尾字节可落在 0x40-0x7E，
// 与引号/括号同域；不按双字节跳过就会把中文字节当成字符串边界，截断 token 流。
inline bool is_gbk_lead(unsigned char c) { return c >= 0x81; }

bool is_lua_ident_start(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool is_lua_ident(char c)
{
    return is_lua_ident_start(c) || (c >= '0' && c <= '9');
}

// 若 s[i] 处是长括号开括号（[[ 或 [=[ …），经 open_len 返回开括号长度
// （2 + 等号数），并返回对应闭括号串（"]]"、"]=]" 等）；否则返回空串。
std::string long_bracket(const std::string& s, size_t i, size_t& open_len)
{
    open_len = 0;
    if (i >= s.size() || s[i] != '[') return "";
    size_t j = i + 1;
    int eq   = 0;
    while (j < s.size() && s[j] == '=') {
        ++eq;
        ++j;
    }
    if (j >= s.size() || s[j] != '[') return "";
    open_len = 2 + eq;
    return std::string("]") + std::string(eq, '=') + std::string("]");
}

bool is_lua_keyword(const std::string& word)
{
    static const char* kKeywords[] = {
        "and",      "break",  "do",   "else", "elseif", "end",  "false", "for",
        "function", "goto",   "if",   "in",   "local",  "nil",  "not",   "or",
        "repeat",   "return", "then", "true", "until",  "while"};
    return std::find(std::begin(kKeywords), std::end(kKeywords), word)
           != std::end(kKeywords);
}

// 词法扫描：跳过注释，产出带行号的 token；短/长字符串保留引号内原始内容
// （require("a.b") 的模块名直接取自 token，不做转义解码，与历史行为一致）。
void lex_lua(const std::string& src, std::vector<LexTok>& out)
{
    const size_t n = src.size();
    size_t i       = 0;
    int line       = 1;
    while (i < n) {
        const unsigned char c = (unsigned char)src[i];

        if (c == '\n') {
            ++line;
            ++i;
            continue;
        }
        if (c == '\r' || c == ' ' || c == '\t') {
            ++i;
            continue;
        }
        if (is_gbk_lead(c)) {
            i += 2;  // GBK 双字节整体跳过，尾字节不参与结构判定
            continue;
        }

        // 注释：-- … 或 --[[ … ]]
        if (c == '-' && i + 1 < n && src[i + 1] == '-') {
            size_t open_len   = 0;
            std::string close = long_bracket(src, i + 2, open_len);
            if (!close.empty()) {
                size_t e = src.find(close, i + 2 + open_len);
                if (e == std::string::npos) return;
                const std::string seg = src.substr(i, e + close.size() - i);
                line += (int)std::count(seg.begin(), seg.end(), '\n');
                i = e + close.size();
            }
            else {
                size_t e = src.find('\n', i + 2);
                if (e == std::string::npos) return;
                i = e;
            }
            continue;
        }

        // 短字符串（内部按 GBK 双字节跳，尾字节可能是引号）
        if (c == '"' || c == '\'') {
            const int start_line = line;
            size_t j             = i + 1;
            while (j < n && src[j] != c) {
                const unsigned char sc = (unsigned char)src[j];
                if (is_gbk_lead(sc)) {
                    if (j + 1 < n && src[j + 1] == '\n') ++line;
                    j += 2;
                    continue;
                }
                if (sc == '\\') {
                    ++j;
                    if (j < n && src[j] == '\n') ++line;
                    ++j;
                    continue;
                }
                if (sc == '\n') ++line;
                ++j;
            }
            out.push_back({LT_STR, src.substr(i + 1, j - (i + 1)), start_line});
            i = (j < n) ? j + 1 : n;
            continue;
        }

        // 长字符串
        if (c == '[') {
            size_t open_len   = 0;
            std::string close = long_bracket(src, i, open_len);
            if (!close.empty()) {
                size_t e = src.find(close, i + open_len);
                if (e == std::string::npos) return;
                const std::string seg = src.substr(i, e + open_len - i);
                out.push_back({LT_STR,
                               src.substr(i + open_len, e - (i + open_len)),
                               line});
                line += (int)std::count(seg.begin(), seg.end(), '\n');
                i = e + close.size();
                continue;
            }
        }

        // 标识符 / 关键字
        if (is_lua_ident_start((char)c)) {
            size_t j = i;
            while (j < n && is_lua_ident(src[j])) ++j;
            const std::string word = src.substr(i, j - i);
            out.push_back({is_lua_keyword(word) ? LT_KW : LT_NAME, word, line});
            i = j;
            continue;
        }

        // 数字（含 0x 十六进制与指数，否则 0x41 会被拆成 NUM "0" +
        // NAME "x41"，把 x41 误报成未绑定全局）
        if ((c >= '0' && c <= '9')
            || (c == '.' && i + 1 < n && src[i + 1] >= '0'
                && src[i + 1] <= '9')) {
            const auto is_hex_digit = [](unsigned char h) {
                return (h >= '0' && h <= '9') || (h >= 'a' && h <= 'f')
                       || (h >= 'A' && h <= 'F');
            };
            const bool is_hex = (c == '0' && i + 1 < n
                                 && (src[i + 1] == 'x' || src[i + 1] == 'X'));
            size_t j          = is_hex ? i + 2 : i;
            if (is_hex) {
                while (j < n) {
                    const unsigned char h = (unsigned char)src[j];
                    if (is_hex_digit(h)) {
                        ++j;
                    }
                    else if (src[j] == '.' && j + 1 < n
                             && is_hex_digit((unsigned char)src[j + 1])
                             && src[j + 1] != '.') {
                        ++j;
                    }
                    else {
                        break;
                    }
                }
                if (j < n && (src[j] == 'p' || src[j] == 'P')) {
                    ++j;
                    if (j < n && (src[j] == '+' || src[j] == '-')) ++j;
                    while (j < n && src[j] >= '0' && src[j] <= '9') ++j;
                }
            }
            else {
                while (j < n) {
                    const unsigned char h = (unsigned char)src[j];
                    if (h >= '0' && h <= '9') {
                        ++j;
                    }
                    else if (src[j] == '.' && j + 1 < n && src[j + 1] != '.') {
                        ++j;  // 1.5，但不吃 1..5 的连接符
                    }
                    else {
                        break;
                    }
                }
                if (j < n && (src[j] == 'e' || src[j] == 'E')) {
                    const size_t save = j;
                    ++j;
                    if (j < n && (src[j] == '+' || src[j] == '-')) ++j;
                    if (j < n && src[j] >= '0' && src[j] <= '9') {
                        while (j < n && src[j] >= '0' && src[j] <= '9') ++j;
                    }
                    else {
                        j = save;  // 1e 不是指数，e 归下一 token
                    }
                }
            }
            out.push_back({LT_NUM, src.substr(i, j - i), line});
            i = j;
            continue;
        }

        // 两字符运算符
        if (i + 1 < n) {
            const std::string two = src.substr(i, 2);
            if (two == ".." || two == "==" || two == "~=" || two == "<="
                || two == ">=" || two == "::" || two == "//") {
                out.push_back({LT_OP, two, line});
                i += 2;
                continue;
            }
        }
        out.push_back({LT_OP, std::string(1, (char)c), line});
        ++i;
    }
}

// ======================== 基线键 ========================

// 控制字符转义，使基线文件保持单行可读；GBK 高位字节原样透传（数据集本身即
// GBK）
std::string key_escape(const std::string& s)
{
    std::string out;
    out.reserve(s.size() + 8);
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = (unsigned char)s[i];
        if (c == '\\') {
            out += "\\\\";
        }
        else if (c == '\n') {
            out += "\\n";
        }
        else if (c == '\r') {
            out += "\\r";
        }
        else if (c < 0x20 || c == 0x7F) {
            char buf[8];
            snprintf(buf, sizeof(buf), "\\x%02X", c);
            out += buf;
        }
        else {
            out += (char)c;
        }
    }
    return out;
}

std::string make_rel_path(const std::string& path, const char* prefix)
{
    std::string s = path;
    std::replace(s.begin(), s.end(), '\\', '/');
    if (prefix && *prefix) {
        std::string pre = prefix;
        std::replace(pre.begin(), pre.end(), '\\', '/');
        if (pre.empty() || pre.back() != '/') pre += '/';
        if (s.size() > pre.size() && s.compare(0, pre.size(), pre) == 0) {
            s = s.substr(pre.size());
        }
    }
    return s;
}

// ======================== 作用域与定义收集 ========================

// `a, b = ...` 的左值判定：从 i 起是 `NAME [, NAME]* =` 形态时，经 eq 返回
// '=' 的下标并返回序列的 token 数（含逗号），否则返回 0。
// 赋值目标是写入、不是读取，且每一个目标都要登记为定义——只认紧邻 '=' 的
// 最后一个目标，会把 `x, y = unpack(t)` 的 x 当成全局读取报出来。
size_t assign_lhs(const std::vector<LexTok>& toks, size_t i, size_t& eq)
{
    const size_t n = toks.size();
    eq             = 0;
    if (i >= n || toks[i].kind != LT_NAME) return 0;

    size_t m = i;
    while (m < n && toks[m].kind == LT_NAME) {
        ++m;
        if (m < n && toks[m].kind == LT_OP && toks[m].text == ",") {
            ++m;
            continue;
        }
        break;
    }
    if (m == i) return 0;
    if (m < n && toks[m].kind == LT_OP && toks[m].text == "=") {
        eq = m;
        return m - i;
    }
    return 0;
}

// 一个文件的静态分析结果：
//   locals  —— 局部名（local / 函数参数 / for 变量），读到即非全局；
//   defs    —— 本文件建立的全局名，跨文件互认；
//   methods —— 本文件定义的方法名，供方法名检测消解。
struct FileScan {
    std::set<std::string> locals;
    std::set<std::string> defs;
    std::set<std::string> methods;
    // `local X = { ... }` 的构造器区间（[local 词元, 配对 } 词元)）。
    // 局部变量的作用域从声明语句**之后**才开始，区间内的 X 解析成全局
    // （运行期为 nil）——候选收集据此不放行。
    std::map<std::string, std::vector<std::pair<size_t, size_t>>> init_scope;

    // locals 是「本文件出现过这个局部名」的平铺集合，分不出它属于哪个块：
    // 内层声明会泄漏到全文件，把外层乃至别的函数里的全局读一起放走。判定
    // 一个读是不是局部，要看声明处的作用域有没有覆盖到这个读。
    // 每项 = {名字词元下标, 作用域锚点词元下标}：名字词元用于识别「这是一次
    // 声明而非读」，锚点用于取作用域终点——`local function f` 的 f 紧跟在
    // function 之后，按名字词元取会算进 f 自己的函数体，f 在体外就失联了。
    std::map<std::string, std::vector<std::pair<size_t, size_t>>> local_decls;
    // 每个词元处最内层作用域容器的终点；锚点词元上的那一项即该局部可见到哪
    std::vector<size_t> scope_end;

    bool is_local(const std::string& name, size_t k) const
    {
        auto it = local_decls.find(name);
        if (it == local_decls.end()) return false;
        return std::any_of(
            it->second.begin(), it->second.end(),
            [this, k](const std::pair<size_t, size_t>& decl) {
                const size_t d = decl.first;   // 名字词元：d > k 是声明之前的读
                const size_t a = decl.second;  // 锚点：作用域从这里算
                if (d > k || a >= scope_end.size()) return false;
                return k <= scope_end[a];
            });
    }
};

// 词元 k 是否落在 `local name = { ... }` 自己的构造器里
bool inside_own_init(const FileScan& fs, const std::string& name, size_t k)
{
    auto it = fs.init_scope.find(name);
    if (it == fs.init_scope.end()) return false;
    return std::any_of(it->second.begin(), it->second.end(),
                       [k](const std::pair<size_t, size_t>& range) {
                           return range.first < k && k < range.second;
                       });
}

void analyze_scope(const std::vector<LexTok>& toks, FileScan& fs)
{
    const size_t n = toks.size();

    // 语句上下文栈：'{' '(' '[' 'f'(function) 'b'(if/for/while/do)
    // 'r'(repeat)。 用来判定一个 `name = ...`
    // 是表构造器字段（不建立全局）还是语句级赋值
    // （建立全局）。只数花括号深度会把表构造器里嵌的函数体
    // （`{ init = function() x = 1 end }`）的 x 当成字段，漏记定义 →
    // 跨文件读者被误报成未绑定全局；反之不区分字段又会把 `{ a = 1 }` 的 a
    // 当全局放行，两者都不行，所以按块栈取"最内层容器"来判。
    std::vector<char> blocks;
    // 与 blocks 同步的开块词元下标：闭块时记下它到哪个词元为止，局部名的
    // 可见范围就是它声明处那个容器的终点。n 作「没有容器」的哨兵。
    std::vector<size_t> open_idx;
    std::vector<size_t> inner_open(n, n);
    std::map<size_t, size_t> close_at;
    std::vector<bool> is_field(n, false);
    bool pending_do = false;  // for / while 头部自带的 do 不单独入栈

    auto is_scope   = [](char c) { return c == 'f' || c == 'b' || c == 'r'; };
    auto push_block = [&blocks, &open_idx, is_scope](char c, size_t at) {
        blocks.push_back(c);
        // 只有块关键字开作用域：`(` `{` 是容器不是作用域，形参的可见期是
        // 整个函数体而不是参数表。
        if (is_scope(c)) open_idx.push_back(at);
    };
    // record=false 只用于 repeat：until 的条件仍看得见循环体里的局部，而条件
    // 的终点静态定不下来，不闭块（可见到文件尾）只会漏判、不会误报。
    auto pop_block
        = [&blocks, &open_idx, &close_at, is_scope](size_t at, bool record) {
              if (blocks.empty()) return;
              const char c = blocks.back();
              blocks.pop_back();
              if (!is_scope(c)) return;
              if (record) close_at[open_idx.back()] = at;
              open_idx.pop_back();
          };

    for (size_t k = 0; k < n; ++k) {
        inner_open[k]   = open_idx.empty() ? n : open_idx.back();
        const LexTok& t = toks[k];
        if (t.kind == LT_KW) {
            if (t.text == "function") {
                push_block('f', k);
            }
            else if (t.text == "if") {
                push_block('b', k);
            }
            else if (t.text == "for" || t.text == "while") {
                push_block('b', k);
                pending_do = true;
            }
            else if (t.text == "do") {
                if (pending_do)
                    pending_do = false;
                else
                    push_block('b', k);
            }
            else if (t.text == "repeat") {
                push_block('r', k);
            }
            else if (t.text == "until") {
                if (!blocks.empty() && blocks.back() == 'r')
                    pop_block(k, false);
            }
            else if (t.text == "end") {
                if (!blocks.empty()
                    && (blocks.back() == 'f' || blocks.back() == 'b'))
                    pop_block(k, true);
            }
            continue;
        }
        if (t.kind != LT_OP) continue;
        if (t.text == "{") {
            push_block('{', k);
        }
        else if (t.text == "(") {
            push_block('(', k);
        }
        else if (t.text == "[") {
            push_block('[', k);
        }
        else if (t.text == ")") {
            if (!blocks.empty() && blocks.back() == '(') pop_block(k, true);
        }
        else if (t.text == "]") {
            if (!blocks.empty() && blocks.back() == '[') pop_block(k, true);
        }
        else if (t.text == "}") {
            while (!blocks.empty() && blocks.back() != '{') pop_block(k, true);
            if (!blocks.empty()) pop_block(k, true);
        }
        else if (t.text == "=" && k > 0 && toks[k - 1].kind == LT_NAME) {
            // 从栈顶往下找最近的 { 或 function：先碰到 '{' 才是表字段
            for (size_t s = blocks.size(); s-- > 0;) {
                if (blocks[s] == '{') {
                    is_field[k - 1] = true;
                    break;
                }
                if (blocks[s] == 'f') break;  // 函数体里是语句
            }
        }
    }

    // 每个词元的可见范围终点：声明处的容器闭在哪，局部就活到哪
    fs.scope_end.resize(n);
    for (size_t k = 0; k < n; ++k) {
        const size_t o = inner_open[k];
        if (o >= n) {
            fs.scope_end[k] = n;
            continue;
        }
        std::map<size_t, size_t>::const_iterator it = close_at.find(o);
        fs.scope_end[k] = (it == close_at.end()) ? n : it->second;
    }

    for (size_t k = 0; k < n; ++k) {
        const LexTok& t = toks[k];
        if (t.kind != LT_KW) continue;

        if (t.text == "local") {
            size_t m = k + 1;
            // local function NAME
            if (m < n && toks[m].kind == LT_KW && toks[m].text == "function") {
                if (m + 1 < n && toks[m + 1].kind == LT_NAME) {
                    fs.locals.insert(toks[m + 1].text);
                    fs.local_decls[toks[m + 1].text].push_back({m + 1, k});
                }
                continue;
            }
            // local a, b, c [= ...]
            while (m < n && toks[m].kind == LT_NAME) {
                fs.locals.insert(toks[m].text);
                fs.local_decls[toks[m].text].push_back({m, k});
                ++m;
                if (m < n && toks[m].kind == LT_OP && toks[m].text == ",") {
                    ++m;
                }
                else {
                    break;
                }
            }
            // local X = { ... }：登记构造器区间。区间内引用 X 拿不到局部
            // 变量（作用域从本语句之后才开始），读到的是全局。
            if (m + 1 < n && toks[m].kind == LT_OP && toks[m].text == "="
                && toks[m + 1].kind == LT_OP && toks[m + 1].text == "{") {
                size_t depth = 0;
                size_t e     = m + 1;
                for (; e < n; ++e) {
                    if (toks[e].kind != LT_OP) continue;
                    if (toks[e].text == "{")
                        ++depth;
                    else if (toks[e].text == "}" && --depth == 0)
                        break;
                }
                if (e < n) {
                    // 区间从 `=` 起算：声明语句里的名字 token 本身不算引用，
                    // 否则 `local X = {` 这行会把 X 自己报出来。
                    for (size_t d = k + 1; d <= m && d < n; ++d)
                        if (toks[d].kind == LT_NAME)
                            fs.init_scope[toks[d].text].push_back({m, e});
                }
            }
            continue;
        }

        if (t.text == "function") {
            // 路径：name(.name | :name)*
            std::vector<std::string> path;
            size_t m = k + 1;
            while (m < n && toks[m].kind == LT_NAME) {
                path.push_back(toks[m].text);
                ++m;
                if (m < n && toks[m].kind == LT_OP
                    && (toks[m].text == "." || toks[m].text == ":")) {
                    ++m;
                }
                else {
                    break;
                }
            }
            if (path.size() == 1) {
                if (!fs.is_local(path[0], k + 1)) fs.defs.insert(path[0]);
            }
            else if (path.size() > 1) {
                fs.methods.insert(path.back());
            }
            // 形参
            if (m < n && toks[m].kind == LT_OP && toks[m].text == "(") {
                ++m;
                int pd = 1;
                while (m < n && pd > 0) {
                    if (toks[m].kind == LT_OP && toks[m].text == "(") {
                        ++pd;
                    }
                    else if (toks[m].kind == LT_OP && toks[m].text == ")") {
                        --pd;
                    }
                    else if (pd == 1 && toks[m].kind == LT_NAME) {
                        fs.locals.insert(toks[m].text);
                        fs.local_decls[toks[m].text].push_back({m, m});
                    }
                    ++m;
                }
            }
            continue;
        }

        if (t.text == "for") {
            // for i = ... do / for k, v in ... do —— 只收循环变量，到 `=` 或
            // `in` 就停。`in` 是关键字（LT_KW）不是运算符，按 LT_OP 判永远
            // 匹配不上，会一路把后面的 token 全塞进 locals：既让窗口内的未知
            // 全局读漏检，又把紧随其后的全局定义（`function helper()`、
            // `flag = true`）顶成"本地名"，跨文件读者反被误报。
            size_t m = k + 1;
            while (m < n) {
                const LexTok& h = toks[m];
                if (h.kind == LT_OP && h.text == "=") break;
                if (h.kind == LT_KW && (h.text == "in" || h.text == "do"))
                    break;
                if (h.kind == LT_NAME) {
                    fs.locals.insert(h.text);
                    fs.local_decls[h.text].push_back({m, m});
                }
                ++m;
            }
            continue;
        }
    }

    // 赋值形态：NAME [, NAME]* = ...
    for (size_t k = 0; k < n; ++k) {
        const LexTok& t = toks[k];
        if (t.kind != LT_NAME) continue;
        size_t eq = 0;
        if (assign_lhs(toks, k, eq) == 0) continue;

        const bool member_write
            = k > 0 && toks[k - 1].kind == LT_OP
              && (toks[k - 1].text == "." || toks[k - 1].text == ":");
        const bool rhs_fn = eq + 1 < n && toks[eq + 1].kind == LT_KW
                            && toks[eq + 1].text == "function";
        // 别名导出：X.f = g 或构造器内 { f = g } —— 字段真的在表里，
        // 按名 call_out 就查得到（docs/guide/call_out.md 规则1 的合法形态）
        const bool rhs_name = eq + 1 < n && toks[eq + 1].kind == LT_NAME;

        if (member_write) {
            // _G.name = ... 与 name = ... 等价：漏记定义会让别处的裸读被
            // 误报成未绑定全局（_G.x = 1 不是表字段、也不是本地名）
            const bool via_g = k > 1 && toks[k - 2].kind == LT_NAME
                               && toks[k - 2].text == "_G";
            if (via_g) {
                fs.defs.insert(t.text);
            }
            else if (rhs_fn || rhs_name) {
                // T.name = function(...) —— 挂在别的表上，属于脚本方法；
                // T.name = g 是别名导出，字段同样在表里。其余写入与方法无关
                fs.methods.insert(t.text);
            }
            continue;
        }

        if (is_field[k]) {
            // 表构造器内的 { name = function(...) } —— 脚本表方法；
            // { name = g } 别名导出同理。先于 locals 判定：与局部同名不改变
            // 「字段在表里」这一事实（chunjie_yh 的 local function + 表内导出
            // 正是这个形态）
            if (rhs_fn || rhs_name) fs.methods.insert(t.text);
            continue;
        }

        if (fs.is_local(t.text, k)) continue;

        // 语句级赋值即建立全局：x = 1、x = function(...) 都算
        // （damage_msg.lua 用 damage_msg = function 定义全局函数，
        //   只归到 methods 会漏掉，把它误报成未绑定全局）
        fs.defs.insert(t.text);
    }

    // rawset(_G, "name", v) —— 与 _G.name = v 同为间接定义全局
    for (size_t k = 0; k + 4 < n; ++k) {
        if (toks[k].kind != LT_NAME || toks[k].text != "rawset") continue;
        if (toks[k + 1].kind != LT_OP || toks[k + 1].text != "(") continue;
        if (toks[k + 2].kind != LT_NAME || toks[k + 2].text != "_G") continue;
        if (toks[k + 3].kind != LT_OP || toks[k + 3].text != ",") continue;
        if (toks[k + 4].kind == LT_STR) fs.defs.insert(toks[k + 4].text);
    }
}

// ======================== 违规 ========================

struct Violation {
    std::string key;  // 基线条目（B:<file>:<lit> / A:<name> / M:<name> /
                      // C:<file>:<name>）
    int line = 0;
    std::string detail;
};

bool is_arith_op(const LexTok& t)
{
    return t.kind == LT_OP && t.text.size() == 1
           && (t.text[0] == '+' || t.text[0] == '-' || t.text[0] == '*'
               || t.text[0] == '/' || t.text[0] == '%' || t.text[0] == '^');
}

// 括号包裹的单个字面量：("a") + 1 与 "a" + 1 同错，括号不改变操作数类型。
// 只认"裸括号里恰好一个字符串字面量"；f("a") + 1 里字符串是实参、操作数是
// 调用返回值，那是合法 Lua，不能一起报（dir<0 看左操作数，dir>0 看右）。
const std::string* paren_literal(const std::vector<LexTok>& toks, int i,
                                 int dir)
{
    const int n = (int)toks.size();
    if (i < 0 || i >= n) return nullptr;
    const LexTok& opener = toks[i];
    if (opener.kind != LT_OP || opener.text.size() != 1) return nullptr;

    const char open_ch  = dir < 0 ? ')' : '(';  // 我们正处在的那半个括号
    const char close_ch = dir < 0 ? '(' : ')';  // 要找的配对括号
    if (opener.text[0] != open_ch) return nullptr;

    int depth = 1;
    for (int j = i + dir; j >= 0 && j < n; j += dir) {
        const LexTok& t = toks[j];
        if (t.kind != LT_OP || t.text.size() != 1) continue;
        if (t.text[0] == open_ch) {
            ++depth;
        }
        else if (t.text[0] == close_ch) {
            if (--depth != 0) continue;
            // 配对到了：括号前若是个"值"，说明这是调用/下标而非操作数
            const int before = dir < 0 ? j - 1 : i - 1;
            if (before >= 0) {
                const LexTok& b = toks[before];
                if (b.kind == LT_NAME || b.kind == LT_STR || b.kind == LT_NUM
                    || (b.kind == LT_OP && !b.text.empty()
                        && (b.text[0] == ')' || b.text[0] == ']')))
                    return nullptr;
            }
            const int inner = dir < 0 ? i - j - 1 : j - i - 1;
            if (inner != 1) return nullptr;
            const LexTok& s = toks[dir < 0 ? j + 1 : i + 1];
            return s.kind == LT_STR ? &s.text : nullptr;
        }
    }
    return nullptr;
}

// 字符串字面量参与算术 —— Lua 没有字符串 + 运算符，运行期必抛
// "attempt to add a 'string' with a 'string'"。引擎与数据集均未给字符串挂
// __add 元方法，故字面量参与算术无一例外会炸（实测 15 处全为真故障）。
void detect_string_arith(const std::vector<LexTok>& toks,
                         const std::string& rel_path,
                         std::vector<Violation>& out)
{
    for (size_t k = 0; k < toks.size(); ++k) {
        if (!is_arith_op(toks[k])) continue;
        const std::string* lit = nullptr;
        if (k > 0 && toks[k - 1].kind == LT_STR) {
            lit = &toks[k - 1].text;
        }
        else if (k + 1 < toks.size() && toks[k + 1].kind == LT_STR) {
            lit = &toks[k + 1].text;
        }
        if (!lit && k > 0) lit = paren_literal(toks, (int)k - 1, -1);
        if (!lit && k + 1 < toks.size())
            lit = paren_literal(toks, (int)k + 1, +1);
        if (!lit) continue;

        Violation v;
        v.line   = toks[k].line;
        v.detail = "string literal involved in '" + toks[k].text
                   + "': Lua has no string arithmetic, use '..' to concatenate";
        v.key    = "B:" + rel_path + ":" + key_escape(lit->substr(0, 48));
        out.push_back(v);
    }
}

// ======================== 防线 7：random 语义 ========================
//
// 引擎全局 random() 走 l_random（src/util/Random.cpp，已废弃）：返回 [0, n-1]、
// 实参经 luaL_checkinteger 拒收非整型 float；Lua 标准库 math.random 返回
// [1, n]。两套语义在语料里并存，混用即线上故障——actions[random(i)] 取到
// t[0] = nil；random(mp / 2) 在 mp 为奇数时抛 "number has no integer
// representation"；math.random(0) 把空区间回绕成全量域大整数。本道只判写法与
// 所选语义是否自洽，不做取值分析：
//   R1 0 基下标     t[random(...)]，或裸 random() 存进局部后 t[name]
//   R2 实参含 '/'   '/' 结果是 float，多半无整数表示（'//' 与 math.floor 的
//                   实参除外）
//   R3 math.random  与字面量 0 比较恒真/恒假；单参 0/负数
//   R4 教材根禁用   lua-default / lua-sample 是新脚本的范本，不留已废弃 API
//
enum RandKind { RAND_NONE, RAND_ENGINE, RAND_MATH };

// 裸 random() 的赋值点：line 供报错引用，tok 供作用域判定（跨函数同名的局部
// 是两个不同的变量，不能当成同一条数据流）
struct BareRandomLocal {
    int line   = 0;
    size_t tok = 0;
};

// k 处是被调用的名字：RAND_ENGINE = 裸 random(...)，RAND_MATH =
// math.random(...)
RandKind rand_call_kind(const std::vector<LexTok>& toks, size_t k)
{
    if (toks[k].kind != LT_NAME || toks[k].text != "random") return RAND_NONE;
    if (k + 1 >= toks.size() || toks[k + 1].kind != LT_OP
        || toks[k + 1].text != "(")
        return RAND_NONE;
    if (k > 0 && toks[k - 1].kind == LT_OP
        && (toks[k - 1].text == "." || toks[k - 1].text == ":")) {
        return (k >= 2 && toks[k - 2].kind == LT_NAME
                && toks[k - 2].text == "math")
                   ? RAND_MATH
                   : RAND_NONE;  // t.random(...) / obj:random(...)
                                 // 不是我们要判的
    }
    return RAND_ENGINE;
}

// open 指向 '('，返回配对 ')' 的下标；无配对返回 toks.size()
size_t match_paren(const std::vector<LexTok>& toks, size_t open)
{
    int depth = 0;
    for (size_t j = open; j < toks.size(); ++j) {
        if (toks[j].kind != LT_OP) continue;
        if (toks[j].text == "(") {
            ++depth;
        }
        else if (toks[j].text == ")") {
            if (--depth == 0) return j;
        }
    }
    return toks.size();
}

// open 指向 '['，返回配对 ']' 的下标；无配对返回 toks.size()
size_t match_bracket(const std::vector<LexTok>& toks, size_t open)
{
    int depth = 0;
    for (size_t j = open; j < toks.size(); ++j) {
        if (toks[j].kind != LT_OP) continue;
        if (toks[j].text == "[") {
            ++depth;
        }
        else if (toks[j].text == "]") {
            if (--depth == 0) return j;
        }
    }
    return toks.size();
}

// open 指向 '{'，返回配对 '}' 的下标；无配对返回 toks.size()
size_t match_brace(const std::vector<LexTok>& toks, size_t open)
{
    int depth = 0;
    for (size_t j = open; j < toks.size(); ++j) {
        if (toks[j].kind != LT_OP) continue;
        if (toks[j].text == "{") {
            ++depth;
        }
        else if (toks[j].text == "}") {
            if (--depth == 0) return j;
        }
    }
    return toks.size();
}

// 实参区间 (open, close) 内会产生「可能没有整数表示的 float」的写法：
//   '/'  浮点除法（math.floor / math.modf 的实参除外——取整后恒有整数表示）
//   '^'  幂运算在 Lua 里产出 float
//   字面量浮点且小数部分非零（2.0 有整数表示，2.5 没有）
// '//' 是另一个 token，本函数不认它。
bool has_non_integer_expr(const std::vector<LexTok>& toks, size_t open,
                          size_t close)
{
    size_t floor_close = 0;
    for (size_t j = open + 1; j < close; ++j) {
        if (j < floor_close) continue;
        const LexTok& t = toks[j];
        if (t.kind == LT_NAME && (t.text == "floor" || t.text == "modf")
            && j >= 2 && j + 1 < close && toks[j - 1].kind == LT_OP
            && toks[j - 1].text == "." && toks[j - 2].kind == LT_NAME
            && toks[j - 2].text == "math" && toks[j + 1].kind == LT_OP
            && toks[j + 1].text == "(") {
            floor_close = match_paren(toks, j + 1);
            continue;
        }
        if (t.kind == LT_OP && (t.text == "/" || t.text == "^")) return true;
        if (t.kind == LT_NUM) {
            const size_t dot = t.text.find('.');
            if (dot != std::string::npos) {
                for (size_t d = dot + 1; d < t.text.size(); ++d) {
                    if (t.text[d] >= '1' && t.text[d] <= '9') return true;
                }
            }
        }
    }
    return false;
}

// 教材根：新脚本的范本，按路径判定。先补一个前导 '\'：--dir 既可以写绝对路径
// 也可以写相对路径（`--dir lua-default` 收集到的就是 `lua-default\x.lua`），
// 两种写法都要落在同一个判定上。
bool under_textbook_root(const std::string& path)
{
    std::string s = "\\" + path;
    std::replace(s.begin(), s.end(), '/', '\\');
    std::transform(s.begin(), s.end(), s.begin(), [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    });
    return s.find("\\lua-default\\") != std::string::npos
           || s.find("\\lua-sample\\") != std::string::npos;
}

// 裸 random() 的结果直接落进变量（R1 的数据流起点）：`local NAME = random(...)`
// 与 `NAME = random(...)`。赋值后还接运算符/字面量的不是裸值（`random(i) + 1`
// 早已是 1 基），跳过。NAME 是表字段还是语句赋值静态难分，只认本文件声明过的
// 局部（宁可漏、不可误报）。
void collect_bare_random_locals(const std::vector<LexTok>& toks,
                                const FileScan& fs,
                                std::map<std::string, BareRandomLocal>& out)
{
    for (size_t k = 0; k + 3 < toks.size(); ++k) {
        size_t name = 0;
        size_t eq   = 0;
        if (toks[k].kind == LT_KW && toks[k].text == "local") {
            if (toks[k + 1].kind != LT_NAME || toks[k + 2].kind != LT_OP
                || toks[k + 2].text != "=")
                continue;
            name = k + 1;
            eq   = k + 2;
        }
        else if (toks[k].kind == LT_NAME && toks[k + 1].kind == LT_OP
                 && toks[k + 1].text == "=" && fs.locals.count(toks[k].text)
                 && (k == 0 || toks[k - 1].kind != LT_OP
                     || (toks[k - 1].text != "." && toks[k - 1].text != "]"))) {
            name = k;
            eq   = k + 1;
        }
        else {
            continue;
        }
        const size_t call = eq + 1;
        if (call + 1 >= toks.size()
            || rand_call_kind(toks, call) != RAND_ENGINE)
            continue;
        const size_t close = match_paren(toks, call + 1);
        if (close == toks.size()) continue;
        if (close + 1 < toks.size()) {
            const LexTok& next = toks[close + 1];
            if (next.kind == LT_OP || next.kind == LT_NUM
                || next.kind == LT_STR)
                continue;
            if (next.text == "(" || next.text == "{" || next.text == "[")
                continue;
        }
        out.emplace(toks[name].text, BareRandomLocal{toks[name].line, name});
    }
}

// 0 基表的构造证据（有证据才豁免，其余照报）：
//   1. `for NAME = 0, ...` 的循环变量被当下标（dice 的 counts、mpms 的 noacc）
//   2. 字面量 0 下标 `T[0]`
//   3. 显式 0 基键 `T = { [0] = ..., [1] = ... }`（wanjie / zaixiang
//   的通缉怪表，
//      表头注释即写明"0 基索引，对应 C++ monster[N]"）
// 对这种表用 0 基 random 下标是正确写法，不判。
void collect_zero_based_tables(const std::vector<LexTok>& toks,
                               std::set<std::string>& out)
{
    std::set<std::string> zero_vars;
    for (size_t k = 0; k + 3 < toks.size(); ++k) {
        if (toks[k].kind != LT_KW || toks[k].text != "for") continue;
        if (toks[k + 1].kind != LT_NAME) continue;
        if (toks[k + 2].kind != LT_OP || toks[k + 2].text != "=") continue;
        if (toks[k + 3].kind != LT_NUM || toks[k + 3].text != "0") continue;
        zero_vars.insert(toks[k + 1].text);
    }
    for (size_t k = 1; k + 1 < toks.size(); ++k) {
        if (toks[k].kind != LT_OP || toks[k].text != "[") continue;
        if (toks[k - 1].kind != LT_NAME) continue;
        const bool zero_literal
            = toks[k + 1].kind == LT_NUM && toks[k + 1].text == "0";
        if (!zero_literal && !zero_vars.count(toks[k + 1].text)) continue;
        out.insert(toks[k - 1].text);
    }
    for (size_t k = 0; k + 2 < toks.size(); ++k) {
        if (toks[k].kind != LT_NAME) continue;
        if (toks[k + 1].kind != LT_OP || toks[k + 1].text != "=") continue;
        if (toks[k + 2].kind != LT_OP || toks[k + 2].text != "{") continue;
        const size_t close = match_brace(toks, k + 2);
        if (close == toks.size()) continue;
        for (size_t j = k + 3; j + 2 < close; ++j) {
            if (toks[j].kind == LT_OP && toks[j].text == "["
                && toks[j + 1].kind == LT_NUM && toks[j + 1].text == "0"
                && toks[j + 2].kind == LT_OP && toks[j + 2].text == "]") {
                out.insert(toks[k].text);
                break;
            }
        }
    }
}

// R1：0 基下标 —— 直接 t[random(...)]，或 t[name] 且 name 是裸 random() 的结果
void detect_random_index(
    const std::vector<LexTok>& toks, const std::string& rel, const FileScan& fs,
    const std::map<std::string, BareRandomLocal>& bare_locals,
    std::vector<Violation>& out)
{
    // 脚本自己定义/遮蔽了 random（如 local random = math.random），0 基判定
    // 无从谈起，跳过本条（R2 与两种 API 都要求整型实参，不受影响）
    if (fs.locals.count("random") || fs.defs.count("random")) return;
    std::set<std::string> zero_tables;
    collect_zero_based_tables(toks, zero_tables);
    for (size_t k = 0; k + 1 < toks.size(); ++k) {
        if (toks[k].kind != LT_OP || toks[k].text != "[") continue;
        const size_t close = match_bracket(toks, k);
        if (close == toks.size() || close < k + 2) continue;
        // 目标表有 0 基构造证据 → 0 基下标正是它要的写法
        if (k > 0 && toks[k - 1].kind == LT_NAME
            && zero_tables.count(toks[k - 1].text))
            continue;

        if (rand_call_kind(toks, k + 1) == RAND_ENGINE
            && match_paren(toks, k + 2) == close - 1) {
            Violation v;
            v.line = toks[k + 1].line;
            v.key  = "R:" + rel + ":idx";
            v.detail
                = "engine random() is 0-based ([0, n-1]); using it as a"
                  " table index reads t[0] = nil. Write random(n) + 1, or"
                  " use math.random(n) which is 1-based";
            out.push_back(v);
            continue;
        }
        if (close != k + 2 || toks[k + 1].kind != LT_NAME) continue;
        const auto it = bare_locals.find(toks[k + 1].text);
        if (it == bare_locals.end()) continue;
        // 跨函数同名：赋值行在使用行之后，或两处之间隔着 function 关键词，说明
        // 这里读的是另一个局部（数据集 mfnpc_1 就是 for 循环变量 i 撞了同名
        // 局部）—— 不判，宁可漏、不可误报。
        if (k < it->second.tok) continue;
        const bool cross_function = std::any_of(
            toks.begin() + it->second.tok + 1, toks.begin() + k,
            [](const LexTok& tok) {
                return tok.kind == LT_KW && tok.text == "function";
            });
        if (cross_function) continue;
        Violation v;
        v.line = toks[k + 1].line;
        v.key  = "R:" + rel + ":idxvar:" + toks[k + 1].text;
        v.detail = "'" + toks[k + 1].text
                   + "' is a raw random() result (0-based, assigned on line "
                   + std::to_string(it->second.line) + "); indexing with it reads"
                     " t[0] = nil. Add +1 at the assignment";
        out.push_back(v);
    }
}

// R2：实参含 '/' → float，多半没有整数表示（luaL_checkinteger 拒收）
void detect_random_float_arg(const std::vector<LexTok>& toks,
                             const std::string& rel,
                             std::vector<Violation>& out)
{
    for (size_t k = 0; k < toks.size(); ++k) {
        const RandKind kind = rand_call_kind(toks, k);
        if (kind == RAND_NONE) continue;
        const size_t open  = k + 1;
        const size_t close = match_paren(toks, open);
        if (close == toks.size() || !has_non_integer_expr(toks, open, close))
            continue;
        Violation v;
        v.line = toks[k].line;
        v.key  = "R:" + rel + ":intarg";
        v.detail = std::string(kind == RAND_MATH ? "math.random" : "random")
                   + " takes an integer argument, but the argument contains"
                     " '/', '^' or a non-zero fractional literal, any of which"
                     " yields a float that may have no integer representation"
                     " (runtime: number has no integer representation). Use"
                     " '//', integer literals, or wrap it in math.floor(...)";
        out.push_back(v);
    }
}

// R3a：单参且为字面量（可带一元负号）的 math.random —— 0 不是"空一点的区间"
void detect_math_random_bound(const std::vector<LexTok>& toks,
                              const std::string& rel,
                              std::vector<Violation>& out)
{
    for (size_t k = 0; k < toks.size(); ++k) {
        if (rand_call_kind(toks, k) != RAND_MATH) continue;
        const size_t open  = k + 1;
        const size_t close = match_paren(toks, open);
        if (close == toks.size()) continue;
        const size_t argc = close - open - 1;
        bool neg          = false;
        size_t lit        = 0;
        if (argc == 1 && toks[open + 1].kind == LT_NUM) {
            lit = open + 1;
        }
        else if (argc == 2 && toks[open + 1].kind == LT_OP
                 && toks[open + 1].text == "-"
                 && toks[open + 2].kind == LT_NUM) {
            neg = true;
            lit = open + 2;
        }
        if (lit == 0) continue;
        char* end         = nullptr;
        const long long n = strtoll(toks[lit].text.c_str(), &end, 0);
        if (!end || *end != '\0') continue;
        const long long bound = neg ? -n : n;
        if (bound > 0) continue;
        Violation v;
        v.line = toks[k].line;
        v.key  = "R:" + rel + ":mrand0";
        v.detail = bound == 0
                       ? std::string("math.random(0) does not return 0: Lua 5.5")
                             + " wraps the empty interval into a full-range"
                             + " integer. Use a literal 0, or math.random(0, n)"
                                 " for a 0-based range"
                       : std::string("math.random with a negative bound raises")
                             + " 'interval is empty' at runtime";
        out.push_back(v);
    }
}

// R3b：单参 math.random 落在 [1, n]，与字面量 0 比较的结果是常量
void detect_math_random_compare(const std::vector<LexTok>& toks,
                                const std::string& rel,
                                std::vector<Violation>& out)
{
    for (size_t k = 0; k < toks.size(); ++k) {
        if (rand_call_kind(toks, k) != RAND_MATH) continue;
        const size_t open  = k + 1;
        const size_t close = match_paren(toks, open);
        if (close == toks.size()) continue;
        if (close - open - 1 != 1)
            continue;  // 两参形式（math.random(0,1)）可取 0
        const bool right = close + 2 < toks.size()
                           && toks[close + 2].kind == LT_NUM
                           && toks[close + 2].text == "0";
        const bool left
            = k >= 4 && toks[k - 4].kind == LT_NUM && toks[k - 4].text == "0";
        if (!right && !left) continue;
        const LexTok& op             = right ? toks[close + 1] : toks[k - 3];
        static const char* kCmpOps[] = {"==", "~=", "<", "<=", ">", ">="};
        if (op.kind != LT_OP
            || std::find(std::begin(kCmpOps), std::end(kCmpOps), op.text)
                   == std::end(kCmpOps))
            continue;
        const bool always
            = op.text == "~=" || op.text == ">" || op.text == ">=";
        Violation v;
        v.line   = toks[k].line;
        v.key    = "R:" + rel + ":mrandcmp";
        v.detail = "math.random with one argument returns at least 1, so '"
                   + op.text + " 0' is "
                   + (always ? "always true" : "never true")
                   + " (0-based habit applied to a 1-based function)";
        out.push_back(v);
    }
}

// R4：教材根禁用已废弃的裸 random()
void detect_textbook_random(const std::vector<LexTok>& toks,
                            const std::string& abs_path, const std::string& rel,
                            std::vector<Violation>& out)
{
    if (!under_textbook_root(abs_path)) return;
    for (size_t k = 0; k < toks.size(); ++k) {
        if (rand_call_kind(toks, k) != RAND_ENGINE) continue;
        Violation v;
        v.line = toks[k].line;
        v.key  = "R:" + rel + ":textbook";
        v.detail
            = "the deprecated global random() must not appear in textbook"
              " scripts (lua-default / lua-sample); use math.random, whose"
              " [1, n] range is the Lua standard";
        out.push_back(v);
    }
}

void detect_random_misuse(const std::vector<LexTok>& toks,
                          const std::string& abs_path, const std::string& rel,
                          const FileScan& fs, std::vector<Violation>& out)
{
    std::map<std::string, BareRandomLocal> bare_locals;
    collect_bare_random_locals(toks, fs, bare_locals);
    detect_random_index(toks, rel, fs, bare_locals, out);
    detect_random_float_arg(toks, rel, out);
    detect_math_random_bound(toks, rel, out);
    detect_math_random_compare(toks, rel, out);
    detect_textbook_random(toks, abs_path, rel, out);
}

// ======================== 防线 8：整型实参 ========================
//
// 绑定形参走 luaL_checkinteger / luaL_optinteger 时，实参必须有整数表示：
// '/' 产出 float，x / 3 在 x 不被整除时直接抛 "number has no integer
// representation"（数据集 lingboweibu 的 start_busy 线上故障，报错形如
// cast: Lua skill cast chan failed ... bad argument #1 to 'start_busy'）。
// 防线7 只判 random / math.random 的实参，其余整型绑定归本道；string.format
// 的 %d/%i/%o/%u/%x 转换符按整型实参同判。
//
// 只判实参里的 '/'：'//' 是另一个 token；math.floor(...) 与 math.modf(...)
// 的结果恒有整数表示，其内部的 '/' 由 has_non_integer_expr 一并放行。字面量
// 浮点、'^'、函数返回的 float 不判。
//
// 间接形态（先存局部、再传给绑定）按 token 顺序追踪：赋值语句的右侧扫完才
// 更新状态，语句右侧的读取看到的是赋值前的值；后续非 float 赋值清除标记；
// 赋值与使用之间隔着 function 的同名局部视为两个变量（与 R1 同口径）——
// 宁可漏、不可误报。

// 整型实参绑定表：绑定名 → 整型的 L 位置（1 起，方法调用含 self）。
// random 归防线7（R2），不在此表；string.format 的位置随格式串变化，单独处理。
// 每行 {"name", "位置,位置"} 的写法是与源码对账的契约：
// tests/unit/test_lua_checker.cpp::IntegerArgBindingsReconcileWithSource 解析
// 本表、逐条比对 src/ 里的 luaL_checkinteger 位置，新增整型绑定而未登记即失败。
struct IntegerArgSpec {
    const char* name;
    const char* l_positions;  // 逗号分隔的 L 位置
};

static const IntegerArgSpec kIntegerArgSpecs[] = {
    {"add", "3"},
    {"add_balance", "2"},
    {"add_magic", "4,5,6,7,9"},
    {"add_money", "2"},
    {"add_object", "4"},
    {"apply_condition", "3,4"},
    {"apprentice", "4"},
    {"base_query", "2"},
    {"begin_fb", "3,4"},
    {"begin_fight", "2,3"},
    {"call_out", "3,4,5"},
    {"call_out_combat", "3,4,5"},
    {"call_out_room", "3,4,5"},
    {"can_join", "2"},
    {"carry_good", "3,4"},
    {"carry_object", "3"},
    {"combat_attack", "4,5"},
    {"create", "2"},
    {"create_family", "3"},
    {"desc", "3"},
    {"do_action_base", "2"},
    {"do_bishi", "4"},
    {"do_emote", "4"},
    {"find", "2,3"},
    {"get_fight_team_char", "2"},
    {"get_team_list", "2,4"},
    {"global_room_name", "1"},
    {"id", "2"},
    {"improve_skill", "3,4"},
    {"inc_skill", "3"},
    {"join_team", "3"},
    {"load", "3"},
    {"lock_data", "2"},
    {"locked", "3"},
    {"move_in", "3"},
    {"name", "2"},
    {"pay_money", "3"},
    {"perform_action", "3"},
    {"present", "3,4,5"},
    {"query_skill", "3"},
    {"receive_curing", "3"},
    {"receive_damage", "3"},
    {"receive_healing", "3"},
    {"receive_poison", "3"},
    {"receive_wound", "3"},
    {"register_char", "5,6,7,8"},
    {"remove_powerup", "2,3"},
    {"revive", "2"},
    {"script_exists", "2"},
    {"select_member", "2"},
    {"set_amount", "2"},
    {"set_heart_beat", "2"},
    {"set_skill", "3"},
    {"set_weight", "2"},
    {"split", "2"},
    {"start_busy", "2"},
    {"start_powerup", "3,4,5"},
    {"throw_weapon", "4"},
    {"unlocked", "2"},
    {"update_recruit", "4,5"},
    {"xrandom", "1"},
};

const std::map<std::string, std::set<int>>& integer_arg_bindings()
{
    static const std::map<std::string, std::set<int>> table = [] {
        std::map<std::string, std::set<int>> t;
        for (const IntegerArgSpec& s : kIntegerArgSpecs) {
            std::set<int> positions;
            const char* p = s.l_positions;
            while (*p) {
                positions.insert(atoi(p));
                while (*p && *p != ',') ++p;
                if (*p == ',') ++p;
            }
            t[s.name] = std::move(positions);
        }
        return t;
    }();
    return table;
}

// 实参按顶层逗号切分：每个实参给出 [begin, end) 的 token 下标。
void split_call_args(const std::vector<LexTok>& toks, size_t open, size_t close,
                     std::vector<std::pair<size_t, size_t>>& out)
{
    size_t depth = 0;
    size_t begin = open + 1;
    for (size_t j = open + 1; j < close; ++j) {
        const LexTok& t = toks[j];
        if (t.kind != LT_OP) continue;
        if (t.text == "(" || t.text == "[" || t.text == "{") {
            ++depth;
        }
        else if (t.text == ")" || t.text == "]" || t.text == "}") {
            if (depth > 0) --depth;
        }
        else if (t.text == "," && depth == 0) {
            out.push_back({begin, j});
            begin = j + 1;
        }
    }
    if (begin < close) out.push_back({begin, close});
}

// 表达式接续 token：换行处出现它，说明表达式还没写完（Lua 没有自动分号，
// `x\n - 2` 就是 x - 2），多行 RHS 不在此断句。
bool is_expr_continuation(const LexTok& t)
{
    if (t.kind == LT_KW) return t.text == "and" || t.text == "or";
    if (t.kind != LT_OP) return false;
    static const char* kOps[] = {
        "+", "-", "*", "/", "%", "^", "==", "~=", "<", ">", "<=", ">=", ".."};
    return std::find(std::begin(kOps), std::end(kOps), t.text)
           != std::end(kOps);
}

// 赋值语句右侧的结束位置（最后一个 token 的下标 + 1）：深度 0 处的 ';'、
// 或换行后既不以运算符接续也不以运算符开头，即语句到此为止。
size_t assign_rhs_end(const std::vector<LexTok>& toks, size_t eq)
{
    int depth  = 0;
    int line   = toks[eq].line;
    size_t end = eq + 1;
    for (size_t j = eq + 1; j < toks.size(); ++j) {
        const LexTok& t = toks[j];
        if (t.kind == LT_OP) {
            if (t.text == "(" || t.text == "[" || t.text == "{") {
                ++depth;
            }
            else if (t.text == ")" || t.text == "]" || t.text == "}") {
                if (depth > 0) --depth;
            }
            else if (t.text == ";" && depth == 0) {
                return j;
            }
        }
        if (depth == 0 && t.line > line) {
            const LexTok& prev = toks[j - 1];
            if (!is_expr_continuation(prev) && !is_expr_continuation(t)
                && t.text != "(" && t.text != "[" && t.text != "{") {
                return j;
            }
        }
        end  = j + 1;
        line = t.line;
    }
    return end;
}

struct IntegerArgEvent {
    size_t pos = 0;    // 排序位：赋值取 RHS 末尾，实参取调用名
    int kind   = 0;    // 0 = 赋值, 1 = 实参读取
    std::string name;  // 赋值：变量名；读取：绑定名
    bool float_rhs   = false;
    size_t decl_tok  = 0;  // 赋值：变量名所在 token（跨函数判定用）
    int decl_line    = 0;
    size_t arg_begin = 0;
    size_t arg_end   = 0;
    int line         = 0;
    int lpos         = 0;
};

void detect_integer_arg_float(const std::vector<LexTok>& toks,
                              const std::string& rel,
                              std::vector<Violation>& out)
{
    const std::map<std::string, std::set<int>>& table = integer_arg_bindings();

    // function 关键词前缀计数：判定赋值与使用是否跨函数（同名不同变量）
    std::vector<int> fn_count(toks.size() + 1, 0);
    for (size_t j = 0; j < toks.size(); ++j) {
        fn_count[j + 1]
            = fn_count[j]
              + (toks[j].kind == LT_KW && toks[j].text == "function" ? 1 : 0);
    }

    std::vector<IntegerArgEvent> events;

    // ---- 赋值：local NAME = ... 与 NAME = ...（字段赋值、for
    // 控制变量除外）----
    for (size_t j = 0; j + 2 < toks.size(); ++j) {
        size_t name_idx = 0;
        if (toks[j].kind == LT_KW && toks[j].text == "local"
            && toks[j + 1].kind == LT_NAME && toks[j + 2].kind == LT_OP
            && toks[j + 2].text == "=") {
            name_idx = j + 1;
        }
        else if (toks[j].kind == LT_NAME && toks[j + 1].kind == LT_OP
                 && toks[j + 1].text == "=") {
            if (j > 0 && toks[j - 1].kind == LT_OP
                && (toks[j - 1].text == "." || toks[j - 1].text == ":")) {
                continue;  // 字段赋值
            }
            if (j > 0 && toks[j - 1].kind == LT_KW
                && (toks[j - 1].text == "local" || toks[j - 1].text == "for")) {
                continue;  // 声明分支已处理 / for 控制变量
            }
            name_idx = j;
        }
        else {
            continue;
        }
        const size_t eq      = name_idx + 1;
        const size_t rhs_end = assign_rhs_end(toks, eq);
        IntegerArgEvent e;
        e.pos       = rhs_end;
        e.kind      = 0;
        e.name      = toks[name_idx].text;
        e.float_rhs = has_non_integer_expr(toks, eq, rhs_end);
        e.decl_tok  = name_idx;
        e.decl_line = toks[name_idx].line;
        events.push_back(e);
    }

    // ---- 调用实参：直接含 '/' 的当场报，含浮点局部的进有序追踪 ----
    for (size_t k = 0; k + 1 < toks.size(); ++k) {
        if (toks[k].kind != LT_NAME) continue;
        if (toks[k + 1].kind != LT_OP || toks[k + 1].text != "(") continue;

        const bool method
            = k > 0 && toks[k - 1].kind == LT_OP && toks[k - 1].text == ":";
        std::string call_name;
        if (method) {
            call_name = toks[k].text;
        }
        else if (k > 1 && toks[k - 1].kind == LT_OP && toks[k - 1].text == "."
                 && toks[k - 2].kind == LT_NAME && toks[k - 2].text == "string"
                 && toks[k].text == "format") {
            call_name = "string.format";
        }
        else if (k > 0 && toks[k - 1].kind == LT_OP
                 && toks[k - 1].text == ".") {
            continue;  // 其他表字段调用，不属绑定
        }
        else {
            call_name = toks[k].text;
        }

        std::vector<int> lpositions;
        if (call_name == "string.format") {
            // 格式串占 L1，第 n 个整型转换符对应 L(n+2) 的 vararg
            if (k + 2 >= toks.size() || toks[k + 2].kind != LT_STR) continue;
            const std::string& fmt = toks[k + 2].text;
            int ordinal            = 0;
            for (size_t p = 0; p < fmt.size(); ++p) {
                if (fmt[p] != '%') continue;
                if (p + 1 < fmt.size() && fmt[p + 1] == '%') {
                    ++p;
                    continue;
                }
                size_t q = p + 1;
                while (q < fmt.size() && strchr("-+ #0", fmt[q]) != nullptr)
                    ++q;
                while (q < fmt.size() && fmt[q] >= '0' && fmt[q] <= '9') ++q;
                if (q < fmt.size() && fmt[q] == '.') {
                    ++q;
                    while (q < fmt.size() && fmt[q] >= '0' && fmt[q] <= '9')
                        ++q;
                }
                if (q < fmt.size() && strchr("diouxX", fmt[q]) != nullptr) {
                    lpositions.push_back(ordinal + 2);
                    ++ordinal;
                }
                p = q;
            }
            if (lpositions.empty()) continue;
        }
        else {
            auto it = table.find(call_name);
            if (it == table.end()) continue;
            lpositions.assign(it->second.begin(), it->second.end());
        }

        const size_t open  = k + 1;
        const size_t close = match_paren(toks, open);
        if (close == toks.size()) continue;
        std::vector<std::pair<size_t, size_t>> args;
        split_call_args(toks, open, close, args);

        for (int lpos : lpositions) {
            if (method && lpos < 2) continue;  // L1 是 self，不是脚本实参
            const size_t arg_idx = (size_t)(lpos - 1 - (method ? 1 : 0));
            if (arg_idx >= args.size()) continue;
            const size_t ab = args[arg_idx].first;
            const size_t ae = args[arg_idx].second;
            if (ab >= ae) continue;

            if (has_non_integer_expr(toks, ab - 1, ae)) {
                Violation v;
                v.line = toks[k].line;
                v.key  = "I:" + rel + ":" + call_name;
                v.detail
                    = call_name
                      + " takes an integer argument, but '/' in the argument"
                        " yields a float that may have no integer"
                        " representation (runtime: number has no integer"
                        " representation). Use '//' or wrap it in"
                        " math.floor(...)";
                out.push_back(v);
                continue;
            }
            const bool has_name = std::any_of(
                toks.begin() + ab, toks.begin() + ae,
                [](const LexTok& tok) { return tok.kind == LT_NAME; });
            if (!has_name) continue;
            IntegerArgEvent e;
            e.pos       = k;
            e.kind      = 1;
            e.name      = call_name;
            e.arg_begin = ab;
            e.arg_end   = ae;
            e.line      = toks[k].line;
            e.lpos      = lpos;
            events.push_back(e);
        }
    }

    // ---- 有序追踪：赋值先于同位读取，语句右侧的读取看到赋值前的值 ----
    std::sort(events.begin(), events.end(),
              [](const IntegerArgEvent& a, const IntegerArgEvent& b) {
                  if (a.pos != b.pos) return a.pos < b.pos;
                  return a.kind < b.kind;
              });

    struct FloatLocal {
        size_t decl_tok;
        int line;
    };
    std::map<std::string, FloatLocal> floats;
    for (const IntegerArgEvent& e : events) {
        if (e.kind == 0) {
            if (e.float_rhs) {
                floats[e.name] = {e.decl_tok, e.decl_line};
            }
            else {
                floats.erase(e.name);
            }
            continue;
        }
        for (size_t t = e.arg_begin; t < e.arg_end; ++t) {
            if (toks[t].kind != LT_NAME) continue;
            auto it = floats.find(toks[t].text);
            if (it == floats.end()) continue;
            if (fn_count[e.pos] > fn_count[it->second.decl_tok]) continue;
            Violation v;
            v.line = e.line;
            v.key  = "I:" + rel + ":" + e.name;
            v.detail
                = e.name + " takes an integer argument; '" + toks[t].text
                  + "' holds a float assigned on line "
                  + std::to_string(it->second.line)
                  + " ('/' there), which may have no integer representation"
                    " (runtime: number has no integer representation). Use"
                    " '//' or math.floor(...) at the assignment";
            out.push_back(v);
            break;  // 一个实参报一次
        }
    }
}

// ======================== 防线 5：call_out 目标可见性 ========================
//
// 注册期引擎按名先查 owner 的脚本表、缺名回退当前执行脚本的表（见
// CLuaEngine::register_callout），两处都查不到即 LOG_ERROR 拒绝注册。
// 规则（docs/guide/call_out.md 规则1）：延迟函数必须是**发起 call_out 的
// 脚本**的返回表字段（含 __index 基链与别名导出）。本道只判「发起脚本的表里
// 有没有」：
//   在表里                   → 通过
//   本文件只以全局/local 定义 → 违规（两处表都查不到，注册必拒）
//   别的脚本的表里有          → NOTE（跨文件 owner 契约形态，需人工核对）
//   何处都无表字段            → 违规（注册必拒）
// 非字面量实参与 remove_call_out 配对不在本道（见文件头盲区4）。

// 注册类 call_out 家族：三者都是「按名挂延迟回调、remove_call_out 按名取消」
// 同一套契约，防线 5 的目标可见性与防线 12 的注册名集合共用这份名单。
static bool is_callout_reg_site(const std::string& text)
{
    return text == "call_out" || text == "call_out_combat"
           || text == "call_out_room";
}

struct CalloutCand {
    size_t file_idx = 0;
    int line        = 0;
    std::string name;
};

void detect_callout_sites(const std::vector<LexTok>& toks,
                          const std::string& rel_path, size_t file_idx,
                          const FileScan& fs, std::vector<Violation>& out,
                          std::vector<CalloutCand>& cross, int& dynamic_count)
{
    for (size_t k = 0; k + 2 < toks.size(); ++k) {
        const LexTok& t = toks[k];
        if (t.kind != LT_NAME) continue;
        if (!is_callout_reg_site(t.text)) continue;
        if (k == 0 || toks[k - 1].kind != LT_OP
            || (toks[k - 1].text != ":" && toks[k - 1].text != "."))
            continue;  // 不是对象方法调用（裸 call_out 归防线3）
        if (toks[k + 1].kind != LT_OP || toks[k + 1].text != "(") continue;
        const LexTok& arg = toks[k + 2];
        if (arg.kind != LT_STR) {
            ++dynamic_count;  // 目标在变量里：静态不可判，出声不判失败
            continue;
        }

        const std::string& name = arg.text;
        if (fs.methods.count(name)) continue;  // 规则1：表里有，通过

        if (fs.defs.count(name) || fs.locals.count(name)) {
            Violation v;
            v.line = t.line;
            v.key  = "C:" + rel_path + ":" + key_escape(name);
            v.detail = "call_out target '" + name
                       + "' is defined in this file but never exported to the "
                         "script table (local/global); registration will be "
                         "rejected at runtime (docs/guide/call_out.md rule 1)";
            out.push_back(v);
            continue;
        }
        cross.push_back({file_idx, t.line, name});
    }
}

// ======================== 引擎绑定白名单（读活表） ========================

void collect_table_keys(lua_State* L, int idx, std::set<std::string>& out)
{
    const int t = lua_absindex(L, idx);
    lua_pushnil(L);
    while (lua_next(L, t) != 0) {
        if (lua_type(L, -2) == LUA_TSTRING) {
            const char* k = lua_tostring(L, -2);
            if (k) out.insert(k);
        }
        lua_pop(L, 1);
    }
}

// _G 的全部键 —— 标准库 + global_funcs + 枚举 + g_Color/START_ROOM/hooks。
// 读活表而非正则扒源码：绑定增减自动跟随，不会漏 lua_setglobal 的间接形态。
void collect_globals(lua_State* L, std::set<std::string>& out)
{
    lua_pushglobaltable(L);
    collect_table_keys(L, -1, out);
    lua_pop(L, 1);
}

// 对象方法 = 注册表里的 "jianghu_object" 元表（__index 指向自身），
// 即 object_methods[] 的全部键 —— self:xxx() 只可能解析到这里。
void collect_object_methods(lua_State* L, std::set<std::string>& out)
{
    lua_getfield(L, LUA_REGISTRYINDEX, "jianghu_object");
    if (lua_istable(L, -1)) collect_table_keys(L, -1, out);
    lua_pop(L, 1);
}

// s:gsub() / t:insert() / f:read() 这类冒号调用走各自标准库元表，
// 与对象方法同为"合法方法名"，一并白名单。
void collect_stdlib_methods(lua_State* L, std::set<std::string>& out)
{
    static const char* kTables[] = {"string", "table",     "io",      "math",
                                    "os",     "coroutine", "package", "debug"};
    for (const char* name : kTables) {
        lua_getglobal(L, name);
        if (lua_istable(L, -1)) collect_table_keys(L, -1, out);
        lua_pop(L, 1);
    }
}

// io 文件句柄的方法（f:seek / f:setvbuf，连同 read/write/close…）挂在 FILE
// 元表上，不在 io 表里——只收 io 表的键会把 f:seek() 误报成未绑定方法。
// 取一个句柄读它的元表即可；NUL 是 Windows 空设备，不落盘。
// 返回 false = 白名单没拿到（helper 缺失或句柄打不开）。此时 m_static 里少了
// FILE 元表的键，f:read() 这类调用会被判成「未绑定方法」——误报还查不出
// 原因，所以调用方必须把它当失败报出来，不许静默降级。
bool collect_file_methods(lua_State* L, std::set<std::string>& out)
{
    lua_getglobal(L, "_check_file_methods");
    if (!lua_isfunction(L, -1)) {
        lua_pop(L, 1);
        return false;
    }
    if (lua_pcall(L, 0, 1, 0) != LUA_OK) {
        lua_pop(L, 1);
        return false;
    }
    bool ok = false;
    if (lua_istable(L, -1)) {
        collect_table_keys(L, -1, out);
        ok = true;
    }
    lua_pop(L, 1);
    return ok;
}

// ======================== require 闭包 ========================

// 校验助手（安装到 Lua 全局）：
//  1. _check_require_closure —— 复用引擎 searcher 的 package.path 解析口径，
//     只查找与编译、不执行模块。返回 (true, "") 或 (false, 解析失败原因)。
//  2. _check_file_methods —— 返回 io 文件句柄的元表（见
//  collect_file_methods）。
//  3. _check_require_path —— 与引擎 searcher 同一套 package.path 解析（见
//     CLuaEngine::init 里的 gbkSearcherLua），只回文件路径、不执行模块；
//     防线9 拿它定位模块源码，再静态取导出面。
const char* k_checker_helpers_lua
    = "function _check_require_closure(modname)\n"
      "    local ok, res = pcall(package.searchers[2], modname)\n"
      "    if ok and type(res) == 'function' then return true, '' end\n"
      "    if ok and type(res) == 'string' then return false, res end\n"
      "    return false, tostring(res)\n"
      "end\n"
      "function _check_require_path(modname)\n"
      "    local modpath = modname:gsub('%.', '/')\n"
      "    for pattern in package.path:gmatch('[^;]+') do\n"
      "        local filepath = pattern:gsub('?', modpath)\n"
      "        local f = io.open(filepath, 'rb')\n"
      "        if f then f:close() return filepath end\n"
      "    end\n"
      "    return nil\n"
      "end\n"
      "function _check_file_methods()\n"
      "    local ok, f = pcall(io.open, 'NUL', 'r')\n"
      "    if not ok or not f then ok, f = pcall(io.tmpfile) end\n"
      "    if not ok or not f then return nil end\n"
      "    local mt = getmetatable(f)\n"
      "    io.close(f)\n"
      "    if type(mt) ~= 'table' then return nil end\n"
      "    local merged = {}\n"
      "    for k, v in pairs(mt) do merged[k] = v end\n"
      "    local ix = mt.__index\n"
      "    if type(ix) == 'table' and ix ~= mt then\n"
      "        for k, v in pairs(ix) do merged[k] = v end\n"
      "    end\n"
      "    return merged\n"
      "end\n";

// 收集字面量 require 调用的模块名（含 require "mod" 无括号写法）；动态形式
// require(name) / require("a" .. b) 计入 dynamic_count，只记 NOTE 不判失败。
// 注释/字符串内容已被词法器跳过，不会误收集。
void collect_require_calls(const std::vector<LexTok>& toks,
                           std::vector<std::string>& out, int& dynamic_count)
{
    dynamic_count = 0;
    for (size_t k = 0; k < toks.size(); ++k) {
        if (toks[k].kind != LT_NAME || toks[k].text != "require") continue;
        if (k > 0 && toks[k - 1].kind == LT_OP
            && (toks[k - 1].text == "." || toks[k - 1].text == ":"))
            continue;  // t.require(...) 是字段访问，不是 require 调用
        if (k + 1 >= toks.size()) continue;

        const LexTok& arg = toks[k + 1];
        if (arg.kind == LT_STR) {
            out.push_back(arg.text);  // require "mod"：无括号的字面量写法
            continue;
        }
        if (arg.kind != LT_OP || arg.text != "(")
            continue;  // require 只是被当值用
        if (k + 2 >= toks.size()) continue;
        if (toks[k + 2].kind != LT_STR) {
            ++dynamic_count;  // require(name)
            continue;
        }
        // require("a.b") 后面还跟着别的 token → 拼接表达式，模块名非字面量
        if (k + 3 < toks.size()
            && !(toks[k + 3].kind == LT_OP && toks[k + 3].text == ")")) {
            ++dynamic_count;
            continue;
        }
        out.push_back(toks[k + 2].text);
    }
}

// ======================== 防线 9：模块表字段对账 ========================
//
// 模块没导出的字段被调用，运行期抛 "attempt to call a nil value (field 'x')"
// —— 数据集 mingjiao_db 把 on_mj_special 定义成全局函数，35 处
// mj_db.on_mj_special(...) 全部取到 nil，cast 当场失败。防线4 只看"语料里
// 有没有人定义过这个名字"，全局定义的同名函数会把这类调用整片放走，故本道
// 把字面量 require 绑定的局部与**该模块自己的导出面**对账：
//   导出面可判 + 字段只被调用（全文件从未被读）→ 缺失即违规
//   导出面不可判（动态键 / 元表 / 返回值不是表）→ 整模块不报
//   局部被重新赋值或以别的方式使用 → 不再跟踪
// 只判调用：`if m.optional then m.optional() end` 这类先探测后调用的可选
// 字段是合法写法。别名转发（local a = m）、经字段保存的 require、
// m.sub.fn() 的 fn 追不到接收者，一律不判 —— 宁可漏、不可误报。

// 模块导出面：known=false 表示静态不可判定，本道对该模块一律不报
struct ModuleSurface {
    bool known = false;
    std::set<std::string> exports;
};

// 字面量 require 绑定的局部；decl 是局部名所在词元（作用域判定用）
struct ModuleBinding {
    std::string name;
    std::string module;
    size_t decl = 0;
};

// 一次接收者字段访问；call=false 是读（探测或当值传递）
struct ModuleFieldUse {
    std::string module;
    std::string field;
    int line  = 0;
    bool call = false;
};

// 语句块深度（只计语句关键字，不计括号/花括号）：function/if/for/while/do/
// repeat 开一块，end/until 收一块，for/while 头部自带的 do 不单独计数。
// pre[k] 是处理词元 k 之前的深度。块栈口径与 analyze_scope 一致（那边还要
// 判表字段，故各自维护）。
void block_depths(const std::vector<LexTok>& toks, std::vector<int>& pre)
{
    pre.assign(toks.size() + 1, 0);
    bool pending_do = false;
    for (size_t k = 0; k < toks.size(); ++k) {
        pre[k + 1]      = pre[k];
        const LexTok& t = toks[k];
        if (t.kind != LT_KW) continue;
        if (t.text == "function" || t.text == "if" || t.text == "repeat") {
            ++pre[k + 1];
        }
        else if (t.text == "for" || t.text == "while") {
            ++pre[k + 1];
            pending_do = true;
        }
        else if (t.text == "do") {
            if (pending_do)
                pending_do = false;
            else
                ++pre[k + 1];
        }
        else if ((t.text == "end" || t.text == "until") && pre[k + 1] > 0) {
            --pre[k + 1];
        }
    }
}

// 模块的返回语句：语句块深度 0 处的 return。没有、或不止一个（分支返回）
// 都判不可判，返回 toks.size()。
size_t top_level_return(const std::vector<LexTok>& toks,
                        const std::vector<int>& pre)
{
    size_t found = toks.size();
    for (size_t k = 0; k < toks.size(); ++k) {
        if (toks[k].kind != LT_KW || toks[k].text != "return") continue;
        if (pre[k] != 0) continue;
        if (found != toks.size()) return toks.size();
        found = k;
    }
    return found;
}

// open 指向 KW "function"，返回配对 end 的下标；无配对返回 toks.size()
size_t match_function_end(const std::vector<LexTok>& toks, size_t open,
                          const std::vector<int>& pre)
{
    const int body = pre[open] + 1;
    for (size_t j = open + 1; j < toks.size(); ++j) {
        if (toks[j].kind == LT_KW && toks[j].text == "end" && pre[j] == body)
            return j;
    }
    return toks.size();
}

// 表构造器顶层键（NAME = …、[ "str" ] = …）。非字面量下标键判不可判（返回
// false）；函数体整体跳过——体内的 x = … 是语句不是键；嵌套表的键不算顶层。
bool collect_ctor_keys(const std::vector<LexTok>& toks, size_t open,
                       const std::vector<int>& pre, std::set<std::string>& out)
{
    const size_t close = match_brace(toks, open);
    if (close == toks.size()) return false;
    size_t depth = 1;
    for (size_t k = open + 1; k < close; ++k) {
        const LexTok& t = toks[k];
        if (t.kind == LT_OP && t.text == "{") {
            ++depth;
            continue;
        }
        if (t.kind == LT_OP && t.text == "}") {
            --depth;
            continue;
        }
        if (depth != 1) continue;
        if (t.kind == LT_KW && t.text == "function") {
            const size_t e = match_function_end(toks, k, pre);
            if (e == toks.size() || e >= close) return false;
            k = e;
            continue;
        }
        if (t.kind == LT_OP && t.text == "[") {
            if (k + 3 >= close || toks[k + 1].kind != LT_STR
                || toks[k + 2].kind != LT_OP || toks[k + 2].text != "]"
                || toks[k + 3].kind != LT_OP || toks[k + 3].text != "=")
                return false;  // [ 表达式 ] = … 运行期才定键
            out.insert(toks[k + 1].text);
            k += 3;
            continue;
        }
        if (t.kind == LT_NAME && k + 1 < close && toks[k + 1].kind == LT_OP
            && toks[k + 1].text == "=")
            out.insert(t.text);
    }
    return true;
}

// `return NAME` 的模块：NAME 恰好被赋值一次、初值是表构造器，之后的
// `NAME . 字段` 写入即导出面。动态下标（NAME [）、元表与 rawset（可能凭空
// 添字段）都判不可判。
bool module_surface_from_var(const std::vector<LexTok>& toks,
                             const std::string& name,
                             const std::vector<int>& pre, ModuleSurface& out)
{
    out.exports.clear();
    out.known = false;

    size_t init_rhs = toks.size();
    int assigns     = 0;
    for (size_t k = 0; k + 2 < toks.size(); ++k) {
        if (toks[k].kind != LT_NAME || toks[k].text != name) continue;
        if (toks[k + 1].kind != LT_OP || toks[k + 1].text != "=") continue;
        if (k > 0 && toks[k - 1].kind == LT_OP
            && (toks[k - 1].text == "." || toks[k - 1].text == ":"
                || toks[k - 1].text == "]"))
            continue;  // 字段写入，不是对模块变量的赋值
        ++assigns;
        init_rhs = k + 2;
    }
    if (assigns != 1) return false;
    if (init_rhs >= toks.size() || toks[init_rhs].kind != LT_OP
        || toks[init_rhs].text != "{")
        return false;

    for (size_t k = 0; k + 1 < toks.size(); ++k) {
        if (toks[k].kind != LT_NAME || toks[k].text != name) continue;
        if (toks[k + 1].kind == LT_OP && toks[k + 1].text == "[") return false;
        if (toks[k + 1].kind != LT_OP || toks[k + 1].text != ".") continue;
        if (k + 2 >= toks.size() || toks[k + 2].kind != LT_NAME) continue;
        const bool write = k + 3 < toks.size() && toks[k + 3].kind == LT_OP
                           && toks[k + 3].text == "=";
        const bool fn    = k > 0 && toks[k - 1].kind == LT_KW
                           && toks[k - 1].text == "function";
        if (write || fn) out.exports.insert(toks[k + 2].text);
    }
    for (size_t k = 0; k + 2 < toks.size(); ++k) {
        if (toks[k].kind != LT_NAME) continue;
        if (toks[k].text != "setmetatable" && toks[k].text != "rawset")
            continue;
        if (k > 0 && toks[k - 1].kind == LT_OP && toks[k - 1].text == ".")
            continue;
        if (toks[k + 1].kind != LT_OP || toks[k + 1].text != "(") continue;
        if (toks[k + 2].kind == LT_NAME && toks[k + 2].text == name)
            return false;
    }

    if (!collect_ctor_keys(toks, init_rhs, pre, out.exports)) {
        out.exports.clear();
        return false;
    }
    out.known = true;
    return true;
}

// 模块导出面：返回表构造器取顶层键，`return NAME` 取 NAME 的字段写入；
// 其余形态（返回调用 / 字面量 / 分支返回 / 无返回）判不可判。
ModuleSurface analyze_module_surface(const std::vector<LexTok>& toks)
{
    ModuleSurface s;
    if (toks.empty()) return s;
    std::vector<int> pre;
    block_depths(toks, pre);
    const size_t ret = top_level_return(toks, pre);
    if (ret == toks.size() || ret + 1 >= toks.size()) return s;
    const LexTok& value = toks[ret + 1];
    if (value.kind == LT_OP && value.text == "{") {
        if (!collect_ctor_keys(toks, ret + 1, pre, s.exports))
            return ModuleSurface();
        s.known = true;
        return s;
    }
    if (value.kind == LT_NAME
        && module_surface_from_var(toks, value.text, pre, s))
        return s;
    return ModuleSurface();
}

// 按模块名取导出面（缓存）：路径解析不到、模块读不到都记为不可判——
// require 解析失败已由防线2 单独报，这里不重复。
const ModuleSurface& resolve_module_surface(
    lua_State* L, const std::string& mod,
    std::map<std::string, ModuleSurface>& cache)
{
    std::map<std::string, ModuleSurface>::const_iterator hit = cache.find(mod);
    if (hit != cache.end()) return hit->second;

    ModuleSurface s;
    lua_getglobal(L, "_check_require_path");
    lua_pushlstring(L, mod.c_str(), mod.size());
    if (lua_pcall(L, 1, 1, 0) == LUA_OK) {
        const char* path = lua_tostring(L, -1);
        if (path && *path) {
            const std::string gbk = load_file_as_gbk(path);
            if (!gbk.empty()) {
                std::vector<LexTok> toks;
                lex_lua(gbk, toks);
                s = analyze_module_surface(toks);
            }
        }
    }
    lua_pop(L, 1);
    return cache.emplace(mod, s).first->second;
}

// 调用点绑定：`local NAME = require("lit")` 与 `local NAME = require "lit"`
// 标识符后面若跟的是这些词元，那个标识符就不是整个表达式：字段访问、调用、
// 索引、拼接与二元运算都还在往下接。别名与绑定收集靠它区分「裸名」与
// 「取值」——local a = m.f() 里 a 拿到的是调用结果，不是 m 那张表。
bool continues_expression(const LexTok& t)
{
    if (t.kind == LT_STR) return true;  // 紧跟字符串 = 无括号调用
    if (t.kind == LT_KW) return t.text == "and" || t.text == "or";
    if (t.kind != LT_OP) return false;
    static const char* const kCont[]
        = {".", ":", "(",  "[",  "..", "+", "-",  "*", "/",
           "%", "^", "==", "~=", "<",  ">", "<=", ">="};
    return std::any_of(std::begin(kCont), std::end(kCont),
                       [&t](const char* s) { return t.text == s; });
}

// 词元 idx 是否可作为「表达式到此为止」的收尾（越界同样算收尾）
bool expression_ends_at(const std::vector<LexTok>& toks, size_t idx)
{
    return idx >= toks.size() || !continues_expression(toks[idx]);
}

void collect_module_bindings(const std::vector<LexTok>& toks,
                             std::vector<ModuleBinding>& out)
{
    // 局部名 -> 模块名。按词元顺序走一遍，别名（local B = A）在源绑定之后
    // 处理，天然只认「源已声明」的形态——否则那是个全局读，与模块无关。
    std::map<std::string, std::string> by_name;
    for (size_t k = 0; k + 3 < toks.size(); ++k) {
        if (toks[k].kind != LT_KW || toks[k].text != "local") continue;
        if (toks[k + 1].kind != LT_NAME) continue;
        if (toks[k + 2].kind != LT_OP || toks[k + 2].text != "=") continue;
        const std::string& lhs = toks[k + 1].text;
        const LexTok& rhs      = toks[k + 3];

        std::string mod;
        if (rhs.kind == LT_NAME && rhs.text == "require") {
            if (k + 4 < toks.size() && toks[k + 4].kind == LT_STR) {
                // require "lit"：无括号写法；其后接 .field 即取的是字段
                if (expression_ends_at(toks, k + 5)) mod = toks[k + 4].text;
            }
            else if (k + 6 < toks.size() && toks[k + 4].kind == LT_OP
                     && toks[k + 4].text == "(" && toks[k + 5].kind == LT_STR
                     && toks[k + 6].kind == LT_OP && toks[k + 6].text == ")") {
                // require("lit")：其后接 .field 即取的是字段，不是模块表
                if (expression_ends_at(toks, k + 7)) mod = toks[k + 5].text;
            }
            else {
                continue;  // 模块名非字面量：防线2 记 NOTE，本道不判
            }
            if (mod.empty()) continue;
        }
        else if (rhs.kind == LT_NAME) {
            // 别名转发：local B = A（A 已是模块绑定）→ B 绑同一模块，链式
            // local c = b 也在这趟顺序里逐级收敛。源未声明、或 A 后面还接着
            // 表达式（local a = m.f()）时都不算别名。
            if (!expression_ends_at(toks, k + 4)) continue;
            std::map<std::string, std::string>::const_iterator it
                = by_name.find(rhs.text);
            if (it == by_name.end()) continue;
            mod = it->second;
        }
        else {
            continue;
        }
        by_name[lhs] = mod;
        out.push_back({lhs, mod, k + 1});
    }
}

// 局部只在「链首字段访问」里出现才跟踪：重新赋值、当值传递、形参同名遮蔽都
// 追不到绑定，继续跟踪只会误报。例外是**别名转发**（local B = A）：那里 A 以
// 源的身份被读，绑定语义一点没变（B 仍指同一模块），放行；A 自己的链首用法
// 在别处照常判，B 也作为绑定进入 collect_module_bindings。
bool binding_is_trackable(const std::vector<LexTok>& toks,
                          const ModuleBinding& b)
{
    for (size_t k = 0; k < toks.size(); ++k) {
        if (toks[k].kind != LT_NAME || toks[k].text != b.name) continue;
        if (k == b.decl) continue;
        // local <new> = <b>：别名声明位，不是链首但也不是别的用法。
        // 必须是裸名收尾——local a = b.f() 里 b 是链首，走下面的常规判定。
        if (k >= 3 && toks[k - 1].kind == LT_OP && toks[k - 1].text == "="
            && toks[k - 2].kind == LT_NAME && toks[k - 3].kind == LT_KW
            && toks[k - 3].text == "local" && expression_ends_at(toks, k + 1))
            continue;
        if (k + 1 >= toks.size() || toks[k + 1].kind != LT_OP
            || (toks[k + 1].text != "." && toks[k + 1].text != ":"))
            return false;
        if (k > 0 && toks[k - 1].kind == LT_OP
            && (toks[k - 1].text == "." || toks[k - 1].text == ":"
                || toks[k - 1].text == "]"))
            return false;  // 是别人的字段，只是撞了名
    }
    return true;
}

// 接收者字段访问：NAME . 字段 / NAME : 字段，以及 require("lit") . 字段。
// 只记链首字段——m.sub.fn() 的 fn 追不到接收者，不判。
void collect_module_field_uses(const std::vector<LexTok>& toks,
                               const std::vector<ModuleBinding>& bindings,
                               std::vector<ModuleFieldUse>& out)
{
    std::map<std::string, std::string> by_name;
    for (const ModuleBinding& b : bindings) by_name[b.name] = b.module;

    for (size_t k = 1; k + 1 < toks.size(); ++k) {
        if (toks[k].kind != LT_OP
            || (toks[k].text != "." && toks[k].text != ":"))
            continue;
        const LexTok& recv = toks[k - 1];
        std::string module;
        if (recv.kind == LT_NAME) {
            std::map<std::string, std::string>::const_iterator it
                = by_name.find(recv.text);
            if (it == by_name.end()) continue;
            module = it->second;
        }
        else if (recv.kind == LT_OP && recv.text == ")" && k >= 4
                 && toks[k - 4].kind == LT_NAME && toks[k - 4].text == "require"
                 && toks[k - 3].kind == LT_OP && toks[k - 3].text == "("
                 && toks[k - 2].kind == LT_STR
                 && match_paren(toks, k - 3) == k - 1
                 && (k < 5 || toks[k - 5].kind != LT_OP
                     || (toks[k - 5].text != "." && toks[k - 5].text != ":"))) {
            module = toks[k - 2].text;  // require("lit").field 直链
        }
        else {
            continue;
        }
        if (toks[k + 1].kind != LT_NAME) continue;
        out.push_back({module, toks[k + 1].text, toks[k].line,
                       k + 2 < toks.size() && toks[k + 2].kind == LT_OP
                           && toks[k + 2].text == "("});
    }
}

// 按（模块, 字段）归并：被读过一次就当可选字段放行；只被调用的字段才与
// 导出面对账，导出面不可判或字段确实在里面则放行。
void detect_module_field_calls(const std::vector<LexTok>& toks,
                               const std::string& rel_path, lua_State* L,
                               std::map<std::string, ModuleSurface>& surfaces,
                               std::vector<Violation>& out,
                               int& surface_unknown)
{
    std::vector<ModuleBinding> bindings;
    collect_module_bindings(toks, bindings);
    std::vector<ModuleBinding> tracked;
    std::copy_if(bindings.begin(), bindings.end(), std::back_inserter(tracked),
                 [&toks](const ModuleBinding& b) {
                     return binding_is_trackable(toks, b);
                 });

    std::vector<ModuleFieldUse> uses;
    collect_module_field_uses(toks, tracked, uses);
    if (uses.empty()) return;

    typedef std::pair<std::string, std::string> FieldKey;  // {模块, 字段}
    std::map<FieldKey, int> calls;                         // 首次调用行号
    std::set<FieldKey> reads;
    for (const ModuleFieldUse& u : uses) {
        const FieldKey key(u.module, u.field);
        if (u.call)
            calls.emplace(key, u.line);
        else
            reads.insert(key);
    }

    for (std::map<FieldKey, int>::const_iterator it = calls.begin();
         it != calls.end(); ++it) {
        if (reads.count(it->first)) continue;  // 被探测过 → 可选字段
        const ModuleSurface& s
            = resolve_module_surface(L, it->first.first, surfaces);
        if (!s.known) {
            ++surface_unknown;  // 导出面判不了 → 整个字段没对账，必须出声
            continue;
        }
        if (s.exports.count(it->first.second)) continue;
        Violation v;
        v.line = it->second;
        v.key  = "F:" + rel_path + ":" + key_escape(it->first.first) + ":"
                 + key_escape(it->first.second);
        v.detail = "module field '" + it->first.second
                   + "' is not exported by require(\"" + it->first.first
                   + "\"); calling it raises \"attempt to call a nil value"
                     " (field '" + it->first.second + "')\" at runtime";
        out.push_back(v);
    }
}

// ======================== 防线 10：脚本必须返回 table ========================
//
// CLuaEngine::load_script 在 lua_pcall 之后用 lua_istable 判 chunk 返回值，
// 非 table 即 LOG_ERROR "script must return a table" 并拒绝挂载——脚本的
// create / hit_ob / do_talk 等字段全部取不到，表现为整块功能静默缺失。
// command/ 模块同理：LuaHook.cpp 的分发器要求 type(mod)=="table"，否则
// log_error "must return a module table" 且该命令永远解析不出来。
// 两处都是运行期才暴露，静态只能在词法层判：
//   1. chunk 顶层（不在任何 function 体内）必须出现过 return，否则返回 nil；
//   2. 顶层 return 的首个表达式若是字面量或 function 字面量，恒非 table。
// 调用、括号、其它表达式形态静态定不了类型，不判。
//
// 受检范围 = 路径里含类型目录组件的文件，与引擎侧口径一一对应：scan_dir 只
// 注册 npc/item/skill/room/condition/data 六个目录，command/ 由 LuaHook.cpp
// 的分发器取用。类型目录之外的文件（damage_msg.lua、quest/*.lua、测试夹具
// 片段）不走这条契约，不在本道。
//
// 根脚本豁免：damage_msg.lua / data/constants.lua / data/hooks.lua /
// data/prelude.lua 由 load_root_script、hook_run_script、prelude_run_script
// 以 lua_pcall(L, 0, 0, 0) 加载，契约是"跑完即可"、不要求返回值。清单按
// 文件名匹配（语料内四个名字各自唯一）；tests/unit/test_lua_checker.cpp 的
// RootScriptExemption/ReconcileWithSource 反查 src/ 的加载点与本清单对账。

bool has_script_contract(const std::string& rel_path)
{
    static const char* kScriptDirs[]
        = {"npc", "item", "skill", "room", "condition", "data", "command"};
    size_t start = 0;
    while (start <= rel_path.size()) {
        size_t end = rel_path.find('/', start);
        if (end == std::string::npos) end = rel_path.size();
        const std::string comp = rel_path.substr(start, end - start);
        const bool is_script_dir
            = std::any_of(std::begin(kScriptDirs), std::end(kScriptDirs),
                          [&comp](const char* d) { return comp == d; });
        if (is_script_dir) return true;
        start = end + 1;
    }
    return false;
}

// 顶层 return 的首个表达式形状；返回 nullptr 表示"静态定不了，不判"。
// 返回的字符串是违规原因（已排除一切可能是 table 的形态）。
const char* top_return_not_table(const std::vector<LexTok>& toks, size_t k)
{
    if (k + 1 >= toks.size()) return "returns nothing (nil)";
    const LexTok& v = toks[k + 1];
    if (v.kind == LT_NUM) return "returns a number";
    if (v.kind == LT_STR) return "returns a string";
    if (v.kind == LT_OP && v.text == "{") return nullptr;  // table 构造器
    if (v.kind == LT_NAME) return nullptr;  // 名字：多半是 local t = {} 的 t
    if (v.kind != LT_KW) return nullptr;
    if (v.text == "nil" || v.text == "true" || v.text == "false")
        return "returns a boolean/nil literal";
    if (v.text == "function") return "returns a function";
    // return 后直接是块结束符 = 空 return，Lua 里等价于 return nil
    if (v.text == "end" || v.text == "until" || v.text == "else"
        || v.text == "elseif" || v.text == "then")
        return "returns nothing (nil)";
    return nullptr;
}

void detect_missing_table_return(const std::vector<LexTok>& toks,
                                 const std::string& rel_path,
                                 std::vector<Violation>& out)
{
    if (!has_script_contract(rel_path) || is_root_script(rel_path)) return;

    // 块栈只区分「在 function 体内」与「其它块」：function/if/for/while/do/
    // repeat 开块，end/until 闭块。for/while 自带的 do 属于该语句本身，不重复
    // 开块（否则它的 end 会把栈弹错层，后续 return 的归属全乱）。
    std::vector<bool> stack;        // true = function 体
    bool expect_do        = false;  // for/while 的 do 尚未出现
    bool found_top_return = false;

    for (size_t k = 0; k < toks.size(); ++k) {
        const LexTok& t = toks[k];
        if (t.kind != LT_KW) continue;

        if (t.text == "function") {
            stack.push_back(true);
        }
        else if (t.text == "for" || t.text == "while") {
            stack.push_back(false);
            expect_do = true;
        }
        else if (t.text == "if" || t.text == "repeat") {
            stack.push_back(false);
        }
        else if (t.text == "do") {
            if (expect_do && !stack.empty() && !stack.back()) {
                expect_do = false;  // 是刚开的 for/while 的 do
            }
            else {
                stack.push_back(false);
            }
        }
        else if (t.text == "end" || t.text == "until") {
            if (!stack.empty()) stack.pop_back();
        }
        else if (t.text == "return") {
            const bool inside_function
                = std::any_of(stack.begin(), stack.end(),
                              [](bool in_function) { return in_function; });
            if (inside_function) continue;  // 函数自己的返回值，与本道无关

            found_top_return = true;
            const char* why  = top_return_not_table(toks, k);
            if (!why) continue;

            Violation v;
            v.line = t.line;
            v.key  = "T:" + rel_path;
            v.detail = std::string("top-level ") + why
                       + ", but load_script requires the chunk to return a "
                         "table (\"script must return a table\" at runtime)";
            out.push_back(v);
        }
    }

    if (found_top_return) return;

    Violation v;
    v.line = 0;
    v.key  = "T:" + rel_path;
    v.detail
        = "script has no top-level return, so the chunk yields nil; "
          "load_script requires the chunk to return a table "
          "(\"script must return a table\" at runtime)";
    out.push_back(v);
}

// ======================== 防线 11：hook / rule 名白名单
// ========================
//
// C++ 只以 CLuaHookCall("<name>") 字面量消费 hooks 表、以
// CLuaRuleCall("<name>") 字面量消费 rules
// 表（缺席即合法：不报错、回落默认逻辑）。由此有两个方向的 静默故障：
//   W 脚本定义了消费点清单之外的名字 —— 引擎永远不会调它，没有任何日志，
//     整段实现等于没写；
//   K 脚本裸调用 hooks.<name>(...) / rules.<name>(...) 而全语料无人定义 ——
//     运行期 "attempt to call a nil value (field '<name>')"。
// 白名单是手抄的，必然漂移：tests/unit/test_lua_checker.cpp 的
// HookWhitelist/ReconcileWithSource 从 src/ 反查全部字面量，与本表双向对账。
const char* const kHookWhitelist[] = {
    "post_accept_object",
    "post_attack",
    "post_buy",
    "post_cast",
    "post_channel",
    "post_combine",
    "post_command",
    "post_create",
    "post_damage",
    "post_fight",
    "post_hit",
    "post_join",
    "post_kill",
    "post_kill_reward",
    "post_kill_settle",
    "post_land",
    "post_look",
    "post_parry",
    "post_receive",
    "post_setup",
    "post_sleep",
    "post_talk",
    "pre_accept_object",
    "pre_attack",
    "pre_buy",
    "pre_cast",
    "pre_channel",
    "pre_combine",
    "pre_command",
    "pre_create",
    "pre_damage",
    "pre_fight",
    "pre_hit",
    "pre_join",
    "pre_kill",
    "pre_kill_reward",
    "pre_kill_settle",
    "pre_land",
    "pre_look",
    "pre_parry",
    "pre_receive",
    "pre_setup",
    "pre_sleep",
    "pre_talk",
};

// rules 表是查询（问句，无事件位置），白名单独立于 hooks
const char* const kRuleWhitelist[] = {
    "channel_group",
    "max_mp_limit",
    "mp_login_limit",
    "rank",
};

bool hook_name_whitelisted(const std::string& table, const std::string& name)
{
    const char* const* begin = table == "rules" ? std::begin(kRuleWhitelist)
                                                : std::begin(kHookWhitelist);
    const char* const* end   = table == "rules" ? std::end(kRuleWhitelist)
                                                : std::end(kHookWhitelist);
    return std::any_of(begin, end,
                       [&name](const char* h) { return name == h; });
}

struct HookCallCand {
    size_t file_idx = 0;
    int line        = 0;
    std::string name;
    std::string table;  // "hooks" / "rules"（K 违例按表措辞与消解）
};

// 收集脚本对目标全局表（hooks / rules）的站点：
//   定义   function <table>.<name>(...)   /   <table>.<name> = <expr>
//   裸调用 <table>.<name>(...)
// 形如 `a.hooks.x` 的字段访问、以及局部变量恰好叫 hooks/rules 的情况都不算。
void collect_hook_sites(const std::vector<LexTok>& toks, const char* table,
                        std::map<std::string, int>& defs,
                        std::map<std::string, int>& calls)
{
    const size_t n = toks.size();
    for (size_t k = 0; k + 2 < n; ++k) {
        if (toks[k].kind != LT_NAME || toks[k].text != table) continue;
        if (k > 0 && toks[k - 1].kind == LT_OP
            && (toks[k - 1].text == "." || toks[k - 1].text == ":"))
            continue;  // 别的表的 hooks 字段
        if (k > 0 && toks[k - 1].kind == LT_NAME) continue;  // 局部遮蔽
        if (toks[k + 1].kind != LT_OP || toks[k + 1].text != "."
            || toks[k + 2].kind != LT_NAME)
            continue;
        const std::string& field = toks[k + 2].text;
        const size_t after       = k + 3;

        // 定义：function hooks.x( —— function 紧挨在 hooks 之前
        if (k > 0 && toks[k - 1].kind == LT_KW
            && toks[k - 1].text == "function") {
            if (!defs.count(field)) defs[field] = toks[k].line;
            continue;
        }
        // 定义：hooks.x = ...
        if (after < n && toks[after].kind == LT_OP && toks[after].text == "=") {
            if (!defs.count(field)) defs[field] = toks[k].line;
            continue;
        }
        // 裸调用：hooks.x(
        if (after < n && toks[after].kind == LT_OP && toks[after].text == "(") {
            if (!calls.count(field)) calls[field] = toks[k].line;
        }
    }
}

// 定义侧当场判（白名单是静态的），调用侧入候选、pass2 用全量定义消解。
// table 决定查哪张全局表与哪份白名单（"hooks" / "rules"）。
void detect_hook_names(const std::vector<LexTok>& toks,
                       const std::string& rel_path, size_t file_idx,
                       const char* table, std::map<std::string, int>& all_defs,
                       std::vector<Violation>& out,
                       std::vector<HookCallCand>& call_cands)
{
    std::map<std::string, int> defs;
    std::map<std::string, int> calls;
    collect_hook_sites(toks, table, defs, calls);

    for (const auto& d : defs) {
        all_defs.insert(d);  // 同名取首个行号
        if (hook_name_whitelisted(table, d.first)) continue;
        Violation v;
        v.line = d.second;
        v.key  = "W:" + rel_path + ":" + key_escape(d.first);
        v.detail = std::string("script defines ") + table + ".'" + d.first
                   + "' but no C++ site consumes it (CLuaHookCall/"
                     "CLuaRuleCall literal); the engine never invokes it, so "
                     "this definition silently never runs";
        out.push_back(v);
    }
    std::transform(calls.begin(), calls.end(), std::back_inserter(call_cands),
                   [file_idx, table](const auto& c) {
                       return HookCallCand{file_idx, c.second, c.first, table};
                   });
}

// ======================== 防线 12：remove_call_out 死移除
// ========================
//
// remove_call_out("<name>") 只能取消**按名字注册**的定时器（l_call_out 收到
// 函数时走 ID 路径，与名字无关）。目标名全语料无人注册 = 这一行永远取消不到
// 任何东西：多半是拼错或注册已改名，定时器照跑，回调在不该发生的时候发生
// （护符到期、中毒解除这类回调尤其致命）。
//
// 名字集合 = 全语料字面量 call_out 家族（call_out / call_out_combat /
// call_out_room）的第 1 个实参。
// 非字面量里，字段链（M.fn）是模块函数——函数引用式注册，按名移除本就管不着；
// **裸标识符**才可能是「变量里存着名字」，那会让集合缺项，检出即整道降级为 NOTE
// （不误判成死移除）。remove_call_out 自己的非字面量实参静态不可判，跳过——
// 与防线5 的盲区4 同源。

struct RemoveCalloutCand {
    size_t file_idx = 0;
    int line        = 0;
    std::string name;
};

// 收集字面量注册名；同时报告「裸标识符式」动态注册（本道的降级条件）
void collect_callout_names(const std::vector<LexTok>& toks,
                           std::set<std::string>& names, bool& bare_dynamic)
{
    for (size_t k = 0; k + 2 < toks.size(); ++k) {
        const LexTok& t = toks[k];
        if (t.kind != LT_NAME) continue;
        if (!is_callout_reg_site(t.text)) continue;
        if (k == 0 || toks[k - 1].kind != LT_OP
            || (toks[k - 1].text != ":" && toks[k - 1].text != "."))
            continue;
        if (toks[k + 1].kind != LT_OP || toks[k + 1].text != "(") continue;
        const LexTok& arg = toks[k + 2];
        if (arg.kind == LT_STR) {
            names.insert(arg.text);
            continue;
        }
        if (arg.kind == LT_NAME) {
            const bool field_chain
                = k + 3 < toks.size() && toks[k + 3].kind == LT_OP
                  && (toks[k + 3].text == "." || toks[k + 3].text == ":");
            if (!field_chain) bare_dynamic = true;
        }
    }
}

void detect_remove_callout(const std::vector<LexTok>& toks, size_t file_idx,
                           std::vector<RemoveCalloutCand>& out)
{
    for (size_t k = 0; k + 2 < toks.size(); ++k) {
        const LexTok& t = toks[k];
        if (t.kind != LT_NAME || t.text != "remove_call_out") continue;
        if (k == 0 || toks[k - 1].kind != LT_OP
            || (toks[k - 1].text != ":" && toks[k - 1].text != "."))
            continue;
        if (toks[k + 1].kind != LT_OP || toks[k + 1].text != "(") continue;
        const LexTok& arg = toks[k + 2];
        if (arg.kind != LT_STR) continue;  // 变量存名字：静态不可判
        out.push_back({file_idx, t.line, arg.text});
    }
}

// ======================== 防线13：数据键解析 ========================

// load("<kind>", "<name>") 的 name 必须能被引擎解析到实体脚本，否则运行期
// 装载落空、拿到 nil / 空对象。解析口径直接问引擎——script_exists 内部就是
// load_script 的那套 m_script_map + 房间中文名映射；在这里复刻一遍路径规则
// 只会和它漂移。
void detect_load_key(const std::vector<LexTok>& toks,
                     const std::string& rel_path, const FileScan& fs,
                     std::vector<Violation>& out, int& dynamic_count)
{
    if (!g_LuaEngine) return;
    for (size_t k = 0; k + 5 < toks.size(); ++k) {
        if (toks[k].kind != LT_NAME || toks[k].text != "load") continue;
        if (k > 0 && toks[k - 1].kind == LT_OP
            && (toks[k - 1].text == "." || toks[k - 1].text == ":"))
            continue;                          // 别的表的 load 字段
        if (fs.is_local("load", k)) continue;  // 局部遮蔽，不是引擎那个 load
        if (toks[k + 1].kind != LT_OP || toks[k + 1].text != "(") continue;
        if (toks[k + 2].kind != LT_STR || toks[k + 3].kind != LT_OP
            || toks[k + 3].text != ",")
            continue;  // 不是 load("<kind>", …) 这个形态
        if (toks[k + 4].kind != LT_STR) {
            ++dynamic_count;  // name 来自变量：静态不可判，出声不判失败
            continue;
        }
        if (toks[k + 5].kind != LT_OP
            || (toks[k + 5].text != ")" && toks[k + 5].text != ","))
            continue;

        const std::string& kind = toks[k + 2].text;
        const std::string& name = toks[k + 4].text;
        LuaScriptType type      = LUA_SCRIPT_NPC;
        if (kind == "room")
            type = LUA_SCRIPT_ROOM;
        else if (kind == "item")
            type = LUA_SCRIPT_ITEM;
        else if (kind == "npc")
            type = LUA_SCRIPT_NPC;
        else if (kind == "skill")
            type = LUA_SCRIPT_SKILL;
        else
            continue;  // fb 走 ItemMgr 的副本工厂，不经 load_script

        // item 有两条不经脚本的构造路径：C++ 特殊类型（coin / fight_room …），
        // 以及"返回空"惯用法（create 分支里 return load("item", "")）。
        if (kind == "item" && (name.empty() || is_cpp_item_type(name)))
            continue;

        if (g_LuaEngine->script_exists(name.c_str(), type)) continue;

        Violation v;
        v.line = toks[k].line;
        v.key  = "L:" + kind + ":" + name;
        v.detail = "load(\"" + kind + "\", \"" + name
                   + "\") resolves to no script under the engine's script "
                     "roots; the engine then falls back to a bare object and "
                     "logs a load failure at runtime";
        out.push_back(v);
    }
}

// ======================== 每文件结果 ========================

struct FileOutcome {
    bool readable  = true;
    bool syntax_ok = false;
    std::string syntax_err;
    std::string require_err;  // 非空 = 闭包解析失败
    int dynamic_count    = 0;
    int callout_contract = 0;  // 防线5：目标在别的脚本表里（NOTE，不判失败）
    // 静态不可判的形态一律出声，不许静默跳过：看不见的漏检和没有漏检在报告
    // 上长得一模一样，后者才叫底线。
    int dynamic_callout  = 0;  // 防线5：call_out 目标不是字面量
    int dynamic_load_key = 0;  // 防线13：load 的 name 不是字面量
    int surface_unknown  = 0;  // 防线9：模块导出面静态不可判，整模块没对账
    std::vector<Violation> violations;  // 新增（未被基线豁免）
    int baselined = 0;
};

// 待全量 script_defs 收集完成后消解的候选
struct Cand {
    size_t file_idx = 0;
    int line        = 0;
    std::string name;
    bool method = false;
    // 接收者是 self：self 恒为引擎压入的对象 userdata，解析口径与其它
    // 接收者（可能是脚本表）不同，见 pass 2 的分流。
    bool self_recv = false;
    // 引用落在 `local X = { ... }` 自己的构造器里：X 此刻还没有作用域，
    // 读到的是全局（nil）——pass 2 直接判违规，不走 all_defs 消解。
    bool self_init = false;
};

bool violation_less(const Violation& a, const Violation& b)
{
    return a.line < b.line;
}

// 词元 k 是链首：前面没有 . : ] —— 它本身是个变量，不是别人的字段。
// 接收者必须是链首才有身份可言，m.sub.fn() 的 sub属于 m，认不得。
bool receiver_is_chain_head(const std::vector<LexTok>& toks, size_t k)
{
    if (k == 0 || toks[k - 1].kind != LT_OP) return true;
    const std::string& t = toks[k - 1].text;
    return t != "." && t != ":" && t != "]";
}

// 基线：key -> 剩余额度
typedef std::map<std::string, int> Budget;

bool load_baseline(const char* path, Budget& out)
{
    FILE* fp = fopen(path, "rb");
    if (!fp) return false;
    char buf[4096];
    while (fgets(buf, sizeof(buf), fp)) {
        std::string line(buf);
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
            line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        ++out[line];
    }
    fclose(fp);
    return true;
}

}  // namespace

// 根脚本按**文件名**判定（声明见 LuaSyntaxChecker.h）：它们由各自的加载器
// 按路径装载，不走数据键契约。两种路径分隔符都认——冒烟拿到的是调用方
// 原样传入的路径，数据集那侧就是反斜杠。
bool is_root_script(const std::string& rel_path)
{
    static const char* kRootScripts[] = {
        "damage_msg.lua",  // GameInit.cpp：load_root_script
        "constants.lua",   // LuaHook.cpp：hook_run_script
        "hooks.lua",       // LuaHook.cpp：hook_run_script
        "prelude.lua",     // LuaBind.cpp：prelude_run_script
    };
    const size_t slash = rel_path.find_last_of("/\\");
    const std::string base
        = (slash == std::string::npos) ? rel_path : rel_path.substr(slash + 1);
    return std::any_of(std::begin(kRootScripts), std::end(kRootScripts),
                       [&base](const char* name) { return base == name; });
}

// 静态不可判的形态逐条出声：看不见的漏检与"没有漏检"在报告上长得一模一样，
// 后者才配叫底线。
static void print_blind_spot_notes(const std::string& file,
                                   const FileOutcome& o)
{
    if (o.dynamic_callout > 0)
        printf(
            "NOTE: %s: %d call_out target(s) taken from a variable - not "
            "statically checked\n",
            file.c_str(), o.dynamic_callout);
    if (o.dynamic_load_key > 0)
        printf(
            "NOTE: %s: %d load() name(s) taken from a variable - not "
            "statically checked\n",
            file.c_str(), o.dynamic_load_key);
    if (o.surface_unknown > 0)
        printf(
            "NOTE: %s: %d module field call(s) skipped - the module's export "
            "surface is not statically determinable\n",
            file.c_str(), o.surface_unknown);
}

// ======================== 校验入口 ========================

// 毫秒墙钟：TIME 行按阶段拆分耗时，慢在哪一段一眼可见
static long long elapsed_ms(std::chrono::steady_clock::time_point since)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now() - since)
        .count();
}

int check_lua_files(lua_State* L, const std::vector<std::string>& files,
                    const CheckLuaOptions* opts)
{
    if (!L) return 1;

    const auto t_start = std::chrono::steady_clock::now();

    // 自持绑定：没有绑定表就无从判断"这个名字引擎绑没绑"。
    // lua_bind_init 幂等，调用方已初始化也无副作用。
    lua_bind_init(L);

    if (luaL_dostring(L, k_checker_helpers_lua) != LUA_OK) {
        printf("ERROR: cannot install check helpers: %s\n",
               lua_tostring(L, -1));
        lua_pop(L, 1);
        return (int)files.size();
    }

    // 白名单（全部读活表）
    std::set<std::string> g_whitelist;
    std::set<std::string> m_static;  // 对象方法 + 标准库冒号方法
    // 仅对象元表的键：self 上唯一可能存在的方法集合（见 pass 2 分流）
    std::set<std::string> m_object;
    collect_globals(L, g_whitelist);
    collect_object_methods(L, m_static);
    collect_object_methods(L, m_object);
    collect_stdlib_methods(L, m_static);
    // setup_failed：检查依据本身没建立起来时必须判失败，否则后面每一条
    // f:read() 都会以「未绑定方法」的形式误报，且没人看得出根因。
    int setup_failed = 0;
    if (!collect_file_methods(L, m_static)) {
        printf(
            "FAIL: cannot establish the io file-handle method whitelist "
            "(_check_file_methods); method checks would misreport every "
            "f:read()/f:seek() call\n");
        ++setup_failed;
    }

    const char* path_prefix = opts ? opts->path_prefix : nullptr;

    std::vector<FileOutcome> outcomes(files.size());
    std::vector<std::string> rel_paths(files.size());
    std::vector<Cand> cands;
    std::vector<CalloutCand> callout_cross;  // 防线5：待全量表定义消解的站点
    std::map<std::string, ModuleSurface>
        module_surfaces;  // 防线9：模块导出面缓存
    std::set<std::string> all_defs;
    std::set<std::string> all_methods;
    std::map<std::string, int> all_hook_defs;     // 防线11：hook 定义（首行号）
    std::map<std::string, int> all_rule_defs;     // 防线11：rule 定义（首行号）
    std::vector<HookCallCand> hook_call_cands;    // 防线11：待消解的裸调用
    std::set<std::string> all_callout_names;      // 防线12：字面量注册的回调名
    std::vector<RemoveCalloutCand> remove_cands;  // 防线12：待消解的死移除
    bool has_dynamic_name_reg = false;  // 防线12：检出裸标识符注册即降级

    // ---- pass 1：语法 / require / 词法 / 作用域 / 候选 ----
    for (size_t i = 0; i < files.size(); ++i) {
        FileOutcome& o = outcomes[i];
        rel_paths[i]   = make_rel_path(files[i], path_prefix);

        const std::string gbk = load_file_as_gbk(files[i].c_str());
        if (gbk.empty()) {
            o.readable = false;
            continue;
        }

        // 防线 1：语法（编译即校验；通过后丢弃 chunk，不执行）。chunkname
        // 带 @：报错按文件名格式化，全路径原样带出
        const std::string chunkname = "@" + files[i];
        if (luaL_loadbuffer(L, gbk.c_str(), gbk.size(), chunkname.c_str())
            != LUA_OK) {
            o.syntax_err
                = lua_tostring(L, -1) ? lua_tostring(L, -1) : "syntax error";
            lua_pop(L, 1);
            continue;
        }
        lua_pop(L, 1);
        o.syntax_ok = true;

        std::vector<LexTok> toks;
        lex_lua(gbk, toks);

        std::vector<std::string> modules;
        collect_require_calls(toks, modules, o.dynamic_count);
        for (const std::string& mod : modules) {
            lua_getglobal(L, "_check_require_closure");
            lua_pushlstring(L, mod.c_str(), mod.size());
            if (lua_pcall(L, 1, 2, 0) != LUA_OK) {
                o.require_err = std::string("require check error: ")
                                + lua_tostring(L, -1);
                lua_pop(L, 1);
                break;
            }
            const bool ok = lua_toboolean(L, -2);
            if (!ok) {
                const char* why = lua_tostring(L, -1);
                o.require_err   = "require(\"" + mod
                                  + "\") cannot resolve: " + (why ? why : "");
            }
            lua_pop(L, 2);
            if (!o.require_err.empty()) break;
        }

        FileScan fs;
        analyze_scope(toks, fs);
        all_defs.insert(fs.defs.begin(), fs.defs.end());
        all_methods.insert(fs.methods.begin(), fs.methods.end());

        detect_string_arith(toks, rel_paths[i], o.violations);

        // 防线7：random 语义（0 基下标 / 非整型实参 / math.random 与 0 基混用）
        detect_random_misuse(toks, files[i], rel_paths[i], fs, o.violations);

        // 防线8：整型实参绑定的 '/' 实参（直接与经局部变量的间接形态）
        detect_integer_arg_float(toks, rel_paths[i], o.violations);

        // 防线5：call_out 注册名在本文件的判定（跨文件的入候选，pass2 消解）
        detect_callout_sites(toks, rel_paths[i], i, fs, o.violations,
                             callout_cross, o.dynamic_callout);

        // 防线9：字面量 require 绑定的局部与其模块导出面的对账
        detect_module_field_calls(toks, rel_paths[i], L, module_surfaces,
                                  o.violations, o.surface_unknown);

        // 防线10：chunk 必须返回 table（load_script / command 分发器的契约）
        detect_missing_table_return(toks, rel_paths[i], o.violations);

        // 防线11：hook/rule 名白名单（定义必须命中 C++
        // 消费点；裸调用必须有定义）
        detect_hook_names(toks, rel_paths[i], i, "hooks", all_hook_defs,
                          o.violations, hook_call_cands);
        detect_hook_names(toks, rel_paths[i], i, "rules", all_rule_defs,
                          o.violations, hook_call_cands);

        // 防线12：remove_call_out 的死移除（注册名入全量集合，站点入候选）
        collect_callout_names(toks, all_callout_names, has_dynamic_name_reg);
        detect_remove_callout(toks, i, remove_cands);

        // 防线13：load("<kind>", "<name>") 的数据键必须解析得到实体脚本
        detect_load_key(toks, rel_paths[i], fs, o.violations,
                        o.dynamic_load_key);

        // require 绑定的局部：它们的接收者身份静态已知，字段调用归防线9 按
        // 模块自己的导出面判，本道的宽口径（「任一脚本定义过」）只会更松。
        std::vector<ModuleBinding> module_bindings;
        collect_module_bindings(toks, module_bindings);
        std::set<std::string> module_locals;
        for (const ModuleBinding& b : module_bindings)
            module_locals.insert(b.name);

        // A1 候选：全局读（先按活 _G 过滤，剩余待全量 script_defs 消解）
        // A2 候选：`x:name(` 冒号调用（先按对象/标准库方法过滤）
        for (size_t k = 0; k < toks.size(); ++k) {
            const LexTok& t = toks[k];
            if (t.kind != LT_NAME) continue;
            const bool has_prev = k > 0;
            const LexTok* prev  = has_prev ? &toks[k - 1] : nullptr;
            const LexTok* next = (k + 1 < toks.size()) ? &toks[k + 1] : nullptr;

            // A2：x:method(
            if (prev && prev->kind == LT_OP && prev->text == ":" && next
                && next->kind == LT_OP && next->text == "(") {
                // 接收者是 `:` 前的那个 token；`foo():bar()` 没有名字，
                // 按普通接收者处理。链首才算 self —— a.self:foo() 里的
                // self 是 a 的字段，跟引擎压入的 self 毫无关系。
                const bool self_recv = k >= 2 && toks[k - 2].kind == LT_NAME
                                       && toks[k - 2].text == "self"
                                       && receiver_is_chain_head(toks, k - 2);
                if (self_recv) {
                    cands.push_back({i, t.line, t.text, true, true, false});
                    continue;
                }
                const bool self_init = inside_own_init(fs, t.text, k);
                if (!self_init) {
                    if (fs.is_local(t.text, k)) continue;
                    if (m_static.count(t.text)) continue;
                }
                cands.push_back({i, t.line, t.text, true, false, self_init});
                continue;
            }

            // A5：x.method( —— 点调用与冒号调用落在同一张表上（差别只在实参
            // 里传不传接收者），换个分隔符就放行等于给拼写错误留了条通道。
            // 接收者身份已知的两类不归本道：require 绑定的局部由防线9 按导出
            // 面判，hooks.<name>( 与 rules.<name>( 由防线11 判，两边都更准，
            // 重复报只是噪声。
            if (prev && prev->kind == LT_OP && prev->text == "." && next
                && next->kind == LT_OP && next->text == "(" && k >= 2
                && toks[k - 2].kind == LT_NAME
                && receiver_is_chain_head(toks, k - 2)) {
                const std::string& recv = toks[k - 2].text;
                if (recv == "hooks" || recv == "rules"
                    || module_locals.count(recv))
                    continue;
                if (recv == "self") {
                    cands.push_back({i, t.line, t.text, true, true, false});
                    continue;
                }
                const bool self_init = inside_own_init(fs, t.text, k);
                if (!self_init) {
                    if (fs.is_local(t.text, k)) continue;
                    if (m_static.count(t.text)) continue;
                }
                cands.push_back({i, t.line, t.text, true, false, self_init});
                continue;
            }

            if (prev && prev->kind == LT_OP
                && (prev->text == "." || prev->text == ":"))
                continue;  // 字段名，不是变量读

            if (prev && prev->kind == LT_KW
                && (prev->text == "local" || prev->text == "function"
                    || prev->text == "goto"))
                continue;
            if (prev && prev->kind == LT_OP && prev->text == "::") continue;
            if (next && next->kind == LT_OP && next->text == "::")
                continue;  // ::label::
            size_t lhs_end = 0;
            if (assign_lhs(toks, k, lhs_end) > 0)
                continue;  // 赋值目标（含 a, b = ... 多目标）是写入、不是读取

            // `local X = { ... X.y ... }`：X 在自己的构造器里还没有作用域，
            // 这里读到的是全局（运行期为 nil）。无条件上报，不看 locals /
            // 白名单 / all_defs——同名全局存在也只是串到别人的表上。
            // （写入形态已在上面按 assign_lhs 跳过：`local a = { a = 1 }` 里
            //  的 `a = 1` 是表字段定义，不是变量读。）
            if (inside_own_init(fs, t.text, k)) {
                cands.push_back({i, t.line, t.text, false, false, true});
                continue;
            }

            if (fs.is_local(t.text, k)) continue;
            if (g_whitelist.count(t.text)) continue;
            cands.push_back({i, t.line, t.text, false, false, false});
        }
    }

    const auto t_scan = std::chrono::steady_clock::now();

    // ---- 定义补充扫描：单文件模式下的跨文件定义 ----
    // 例：city_zeng.lua 用 YOUNG_WOMAN1，它定义在 data/constants.lua；
    // 只扫一个文件时不知道，会误报成"未绑定全局"。
    // 定义源自己坏了同样会把误报留给别人：读不到 = 整份定义丢失，语法坏 =
    // 词法在残缺源上产出残缺定义。两者都必须出声，不能 continue 掉。
    int definition_root_failed = 0;
    if (opts) {
        std::set<std::string> scanned(files.begin(), files.end());
        for (const std::string& root : opts->definition_roots) {
            if (root.empty()) continue;
            std::vector<std::string> extra;
            collect_lua_files(root, extra);
            for (size_t i = 0; i < extra.size(); ++i) {
                if (scanned.count(extra[i])) continue;  // 已在待检集里扫过
                scanned.insert(extra[i]);
                const std::string gbk = load_file_as_gbk(extra[i].c_str());
                if (gbk.empty()) {
                    printf(
                        "FAIL: %s\n  cannot read file (definition root; its "
                        "definitions are lost, which misreports other files)\n",
                        extra[i].c_str());
                    ++definition_root_failed;
                    continue;
                }
                const std::string chunkname = "@" + extra[i];
                if (luaL_loadbuffer(L, gbk.c_str(), gbk.size(),
                                    chunkname.c_str())
                    != LUA_OK) {
                    const char* err = lua_tostring(L, -1);
                    printf("FAIL: %s\n  %s (definition root)\n",
                           extra[i].c_str(), err ? err : "syntax error");
                    lua_pop(L, 1);
                    ++definition_root_failed;
                    continue;
                }
                lua_pop(L, 1);
                std::vector<LexTok> toks;
                lex_lua(gbk, toks);
                FileScan fs;
                analyze_scope(toks, fs);
                all_defs.insert(fs.defs.begin(), fs.defs.end());
                all_methods.insert(fs.methods.begin(), fs.methods.end());
                // 防线11：单文件模式下，别处定义的 hook/rule 也要进全量集合，
                // 否则本文件的裸调用会被误判成「无人定义」。
                std::map<std::string, int> extra_defs;
                std::map<std::string, int> extra_calls;
                collect_hook_sites(toks, "hooks", extra_defs, extra_calls);
                for (const auto& d : extra_defs) all_hook_defs.insert(d);
                extra_defs.clear();
                extra_calls.clear();
                collect_hook_sites(toks, "rules", extra_defs, extra_calls);
                for (const auto& d : extra_defs) all_rule_defs.insert(d);
                // 防线12：跨根的注册也算数——A 文件移除、B 文件注册是常态
                collect_callout_names(toks, all_callout_names,
                                      has_dynamic_name_reg);
            }
        }
    }

    // ---- pass 2：用全量脚本定义消解候选 ----
    for (const Cand& c : cands) {
        if (c.self_init) {
            // 作用域规则：局部变量从声明语句之后才可见，`local X = { ... }`
            // 构造器里的 X 必然读到全局（nil 或串台到别人的表）——不消解、
            // 不豁免，直接判违规。
            Violation v;
            v.line = c.line;
            v.key  = "I:" + c.name;
            v.detail = "local '" + c.name
                       + "' is used inside its own initializer (local "
                       + c.name + " = {...}); its scope starts after the "
                         "declaration, so this reads the global";
            outcomes[c.file_idx].violations.push_back(v);
            continue;
        }
        if (c.method) {
            if (c.self_recv) {
                // self 是引擎压入的对象 userdata（lua_bind_push_object →
                // jianghu_object 元表），脚本表字段在它上面不可达：按名在
                // 「某个脚本里定义过」放行只会放走必炸的调用，故只认元表键。
                if (m_object.count(c.name)) continue;
            }
            else if (all_methods.count(c.name))
                continue;  // 任一脚本已定义
            Violation v;
            v.line = c.line;
            v.key  = "M:" + c.name;
            v.detail = c.self_recv
                           ? "method '" + c.name
                                 + "' is not on the object metatable; self is "
                                   "the engine-pushed object, so script-table "
                                   "functions cannot resolve through it"
                           : "method '" + c.name
                                 + "' is not bound on the object metatable, not "
                                   "a stdlib ':'-call method, and not defined "
                                   "by any script";
            outcomes[c.file_idx].violations.push_back(v);
        }
        else {
            if (all_defs.count(c.name)) continue;  // 任一脚本已定义
            Violation v;
            v.line = c.line;
            v.key  = "A:" + c.name;
            v.detail
                = "global '" + c.name
                  + "' is not bound by the engine nor defined by any script";
            outcomes[c.file_idx].violations.push_back(v);
        }
    }

    // ---- 防线 5 的跨文件候选：目标在别的脚本表里 → NOTE（owner 契约形态，
    // 需人工核对 owner 的脚本确实定义它）；任何表里都没有 → 违规 ----
    for (const CalloutCand& c : callout_cross) {
        if (all_methods.count(c.name)) {
            ++outcomes[c.file_idx].callout_contract;
            continue;
        }
        Violation v;
        v.line = c.line;
        v.key  = "C:" + rel_paths[c.file_idx] + ":" + key_escape(c.name);
        v.detail = "call_out target '" + c.name
                   + "' is not a field of any script table; registration will "
                     "be rejected at runtime (docs/guide/call_out.md rule 1)";
        outcomes[c.file_idx].violations.push_back(v);
    }

    // ---- 防线 11 的跨文件候选：脚本裸调用 hooks.<name>( / rules.<name>(，
    // ---- 全语料无人定义 → 运行期 "attempt to call a nil value"
    for (const HookCallCand& c : hook_call_cands) {
        const std::map<std::string, int>& defs
            = c.table == "rules" ? all_rule_defs : all_hook_defs;
        if (defs.count(c.name)) continue;
        Violation v;
        v.line = c.line;
        v.key  = "K:" + rel_paths[c.file_idx] + ":" + key_escape(c.name);
        v.detail = c.table + " '" + c.name
                   + "' is called but no script defines it; the call raises "
                     "\"attempt to call a nil value (field '" + c.name
                     + "')\" at runtime";
        outcomes[c.file_idx].violations.push_back(v);
    }

    // ---- 防线 12 的跨文件候选：remove_call_out 的目标全语料无人注册 ----
    // ---- → 定时器根本没被取消过，回调照跑（死移除）
    for (const RemoveCalloutCand& c : remove_cands) {
        if (all_callout_names.count(c.name)) continue;
        // 检出过裸标识符注册：名字可能就存在那样的变量里，集合缺项，不误判
        if (has_dynamic_name_reg) continue;
        Violation v;
        v.line = c.line;
        v.key  = "D:" + rel_paths[c.file_idx] + ":" + key_escape(c.name);
        v.detail = "remove_call_out(\"" + c.name
                   + "\") has no matching call_out family registration anywhere "
                     "in the corpus: the timer was never cancelled, so the "
                     "callback still fires (typo or renamed registration)";
        outcomes[c.file_idx].violations.push_back(v);
    }

    // ---- 防线 6：钩子冒烟（默认开，--no-smoke 关）----
    // 排在基线之前：冒烟翻出的存量错误同样走基线豁免，门禁只拦新增。
    SmokeReport smoke;
    long long smoke_ms = 0;
    if (!opts || opts->smoke) {
        const auto t_smoke = std::chrono::steady_clock::now();
        smoke              = smoke_check_scripts(L, files);
        smoke_ms           = elapsed_ms(t_smoke);

        std::map<std::string, size_t> by_path;
        for (size_t i = 0; i < files.size(); ++i) by_path[files[i]] = i;
        for (const SmokeViolation& sv : smoke.violations) {
            std::map<std::string, size_t>::const_iterator it
                = by_path.find(sv.file);
            if (it == by_path.end()) continue;
            Violation v;
            v.line   = 0;  // 冒烟错误没有源码行号，错误信息自带现场
            v.key    = "S:" + sv.hook;
            v.detail = sv.hook + ": " + sv.message;
            outcomes[it->second].violations.push_back(v);
        }
    }

    // ---- 基线 ----
    Budget budget;
    const bool writing_baseline = opts && opts->write_baseline;
    const bool have_baseline = !writing_baseline && opts && opts->baseline_path
                               && load_baseline(opts->baseline_path, budget);

    std::vector<std::string> all_keys;  // 供 --write-baseline 落盘
    for (size_t i = 0; i < files.size(); ++i) {
        FileOutcome& o = outcomes[i];
        std::sort(o.violations.begin(), o.violations.end(), violation_less);
        std::transform(o.violations.begin(), o.violations.end(),
                       std::back_inserter(all_keys),
                       [](const Violation& v) { return v.key; });
        if (!have_baseline) continue;

        std::vector<Violation> fresh;
        for (const Violation& v : o.violations) {
            Budget::iterator it = budget.find(v.key);
            if (it != budget.end() && it->second > 0) {
                --it->second;
                ++o.baselined;
            }
            else {
                fresh.push_back(v);
            }
        }
        o.violations.swap(fresh);
    }

    // resolve = 定义补充扫描 + pass2 + 基线过滤；冒烟夹在中间，单独扣掉
    const long long resolve_ms = elapsed_ms(t_scan) - smoke_ms;
    const auto t_output        = std::chrono::steady_clock::now();

    // ---- 输出 ----
    // 语法/读取失败是基线豁免不掉的硬错误，写基线模式也必须照报：只顾落盘
    // 会把一棵语法写坏的树"洗绿"。require 失败与违规互不遮蔽，一并打印。
    // 定义源的读取/语法失败同样计入——它们不在 files 里，但坏一个就足以让
    // 被检文件多出一批「未绑定」误报，不能只印不判。
    int failed  = definition_root_failed + setup_failed;
    int success = 0;
    for (size_t i = 0; i < files.size(); ++i) {
        const FileOutcome& o = outcomes[i];
        if (!o.readable) {
            printf("FAIL: %s\n  cannot read file\n", files[i].c_str());
            ++failed;
            continue;
        }
        if (!o.syntax_ok) {
            printf("FAIL: %s\n  %s\n", files[i].c_str(), o.syntax_err.c_str());
            ++failed;
            continue;
        }

        // 写基线时违规交给基线接管，不逐条打印
        const bool show_viol = !writing_baseline && !o.violations.empty();
        if (show_viol || !o.require_err.empty()) {
            printf("FAIL: %s\n", files[i].c_str());
            if (!o.require_err.empty()) {
                printf("  %s\n", o.require_err.c_str());
            }
            if (show_viol) {
                for (const Violation& v : o.violations) {
                    if (v.line > 0)
                        printf("  line %d: %s\n", v.line, v.detail.c_str());
                    else
                        printf("  %s\n", v.detail.c_str());  // 冒烟类，无行号
                }
            }
            if (o.dynamic_count > 0) {
                printf(
                    "NOTE: %s: %d dynamic require(...) not statically "
                    "checked\n",
                    files[i].c_str(), o.dynamic_count);
            }
            if (o.callout_contract > 0) {
                printf(
                    "NOTE: %s: %d call_out target(s) live in another "
                    "file's table (owner-contract pattern - confirm the "
                    "owner's script defines it)\n",
                    files[i].c_str(), o.callout_contract);
            }
            print_blind_spot_notes(files[i], o);
            if (o.baselined > 0) {
                printf("NOTE: %s: %d pre-existing violation(s) baselined\n",
                       files[i].c_str(), o.baselined);
            }
            ++failed;
            // 门禁可能被数据打进崩溃：逐条落盘，崩在哪个文件当场可见
            fflush(stdout);
            continue;
        }
        if (o.dynamic_count > 0) {
            printf("NOTE: %s: %d dynamic require(...) not statically checked\n",
                   files[i].c_str(), o.dynamic_count);
        }
        if (o.callout_contract > 0) {
            printf(
                "NOTE: %s: %d call_out target(s) live in another file's "
                "table (owner-contract pattern - confirm the owner's "
                "script defines it)\n",
                files[i].c_str(), o.callout_contract);
        }
        print_blind_spot_notes(files[i], o);
        if (o.baselined > 0) {
            printf("NOTE: %s: %d pre-existing violation(s) baselined\n",
                   files[i].c_str(), o.baselined);
        }
        printf("OK:   %s\n", files[i].c_str());
        ++success;
        fflush(stdout);  // 同上：崩溃时能定位到最后一个完成的文件
    }

    const long long output_ms = elapsed_ms(t_output);

    // ---- 写基线（存量清理的引导手段；违规本身不判失败）----
    if (writing_baseline) {
        if (!opts->baseline_path) {
            printf("ERROR: write_baseline needs baseline_path\n");
            return (int)files.size();
        }
        std::sort(all_keys.begin(), all_keys.end());
        FILE* fp = fopen(opts->baseline_path, "wb");
        if (!fp) {
            printf("ERROR: cannot write baseline: %s\n", opts->baseline_path);
            return (int)files.size();
        }
        fputs("# --check-lua 基线：存量违规豁免条目（只拦新增）。\n", fp);
        fputs("# 修掉一条就删一条，本文件只减不增。\n", fp);
        for (const std::string& k : all_keys) {
            fputs(k.c_str(), fp);
            fputc('\n', fp);
        }
        fclose(fp);
        printf("BASELINE: wrote %d entr%s to %s\n", (int)all_keys.size(),
               all_keys.size() == 1 ? "y" : "ies", opts->baseline_path);
    }

    // 基线残留 = 已修好，提示清理（不判失败）
    if (have_baseline) {
        int stale = 0;
        for (Budget::iterator it = budget.begin(); it != budget.end(); ++it)
            if (it->second > 0) stale += it->second;
        if (stale > 0) {
            printf("NOTE: baseline: %d entr%s already fixed - remove from %s\n",
                   stale, stale == 1 ? "y" : "ies", opts->baseline_path);
        }
    }

    // ---- 耗时：按阶段拆开，慢在哪一段一眼可见 ----
    const long long total_ms = elapsed_ms(t_start);
    const long long scan_ms  = total_ms - elapsed_ms(t_scan);
    printf(
        "\nTIME: total %lld ms | scan %lld | resolve %lld | smoke %lld"
        " | output %lld\n",
        total_ms, scan_ms, resolve_ms, smoke_ms, output_ms);
    if (!opts || opts->smoke) {
        printf(
            "TIME: smoke: %d script(s) drove %d hook(s), %d skipped,"
            " slowest %lld ms (%s)\n",
            smoke.scripts, smoke.hooks, smoke.skipped, smoke.slowest_ms,
            smoke.slowest_script.c_str());
    }

    // 降级条件是语料级的：存在裸标识符式动态注册时死移除判不了，说明白而不是
    // 悄悄跳过——否则下一个人会以为这道检查在工作。
    if (has_dynamic_name_reg) {
        printf(
            "NOTE: dynamic call_out registrations (non-literal, non-field "
            "argument) present: remove_call_out targets were NOT checked this "
            "run\n");
    }
    printf("\n%d file(s) OK, %d file(s) FAILED\n", success, failed);
    return failed;
}

// ======================== 命令行入口 ========================

int run_lua_checker(const char* cmdLine)
{
    const char* p = strstr(cmdLine, "--check-lua");
    if (!p) {
        printf("ERROR: --check-lua flag found but cannot parse\n");
        return 1;
    }
    p = skip_arg(p + strlen("--check-lua"));

    std::string configPath = "config.ini";
    std::string dirPath;
    std::string baselinePath;
    bool writeBaseline = false;
    bool smoke         = true;  // 防线6 默认开
    std::vector<std::string> files;

    // 旗标顺序无关；其余参数视为待检文件
    while (*p) {
        p = skip_arg(p);
        if (!*p) break;
        if (strncmp(p, "--config", 8) == 0) {
            configPath = extract_arg(p = skip_arg(p + 8));
        }
        else if (strncmp(p, "--dir", 5) == 0) {
            dirPath = extract_arg(p = skip_arg(p + 5));
        }
        else if (strncmp(p, "--baseline", 10) == 0) {
            baselinePath = extract_arg(p = skip_arg(p + 10));
        }
        else if (strncmp(p, "--write-baseline", 16) == 0) {
            p += 16;
            writeBaseline = true;
        }
        else if (strncmp(p, "--no-smoke", 10) == 0) {
            p += 10;
            smoke = false;
        }
        else if (strncmp(p, "--smoke", 7) == 0) {
            p += 7;  // 兼容写法：冒烟本就是默认开
        }
        else {
            files.push_back(extract_arg(p));
        }
    }

    if (dirPath.empty() && files.empty()) {
        printf(
            "usage: jianghu.exe --check-lua [--config <ini>] [--dir <path>]\n"
            "                    [--baseline <file>] [--write-baseline]\n"
            "                    [--no-smoke]\n"
            "                    <file.lua> ...\n"
            "  hook smoke (create/do_use) is ON by default; --no-smoke\n"
            "  turns it off. Hook errors, errors swallowed by script pcall,\n"
            "  and module-body errors become violations.\n");
        return 1;
    }
    // 写基线必须知道往哪写：既无 --dir（提供缺省位置）也无 --baseline
    if (writeBaseline && dirPath.empty()) {
        printf(
            "ERROR: --write-baseline needs --dir <path> or --baseline "
            "<file>\n");
        return 1;
    }

    // --dir 打错 / 目录里一个 .lua 都没有：不能当"全部通过"，门禁会假绿。
    // 这里先收集再校验，避免走到最后打出 "0 file(s) OK, 0 file(s) FAILED"
    // 就退出。收集不依赖配置与引擎，放在 ini_load 之前。
    if (!dirPath.empty()) collect_lua_files(dirPath, files);
    if (files.empty()) {
        const DWORD attr = GetFileAttributesA(dirPath.c_str());
        if (attr != INVALID_FILE_ATTRIBUTES
            && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            printf("ERROR: no .lua file under --dir %s\n", dirPath.c_str());
        }
        else {
            printf("ERROR: --dir does not exist: %s\n", dirPath.c_str());
        }
        return 1;
    }

    ini_load(configPath.c_str());

    CLuaEngine* engine      = CLuaEngine::instance();
    const char* luaRoot     = ini_get("lua", "script_root", "lua");
    const char* defaultRoot = ini_get("lua", "default_script_root", "");
    if (!engine->init(luaRoot, defaultRoot)) {
        printf("ERROR: Lua engine init failed\n");
        return 1;
    }
    lua_State* L = engine->get_state();

    // 未显式指定时，基线随 --dir 落在被检根目录下。
    // 写模式同样需要这个位置——正是它决定往哪写。
    if (baselinePath.empty() && !dirPath.empty()) {
        baselinePath = dirPath + "\\check_lua_baseline.txt";
    }

    CheckLuaOptions opts;
    opts.path_prefix    = dirPath.empty() ? nullptr : dirPath.c_str();
    opts.baseline_path  = baselinePath.empty() ? nullptr : baselinePath.c_str();
    opts.write_baseline = writeBaseline;
    opts.smoke          = smoke;
    // 跨文件定义的来源：两个脚本根都扫，单文件模式才不会把脚本自定义全局
    // （constants.lua 的图标常量、damage_msg.lua 的全局函数）误报成未绑定
    {
        const char* roots[2] = {ini_get("lua", "script_root", ""),
                                ini_get("lua", "default_script_root", "")};
        for (const char* r : roots) {
            if (r && *r) opts.definition_roots.push_back(r);
        }
    }

    const int failed = check_lua_files(L, files, &opts);

    engine->shutdown();
    return failed ? 1 : 0;
}
