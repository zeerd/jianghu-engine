/** @file StringUtil.cpp @brief 通用字符串工具函数  */

#include "StringUtil.h"
#include "../object/Global.h"

#include "IniParser.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

// 通讯帧 XOR 密钥的内置默认值（历史硬编码密钥）：留空配置时的回退基线，
// 旧客户端不升级也能互联。配置 [security] comm_key 给出非空值时改用它，
// 服务端与 CLI 必须写成同一份（见 docs/design/encryption.md）。
// 空值一律回退默认：密钥长度为 0 会让游标恒停在 key[0] 上越界读。
const char kDefaultCommKey[] = "\15L\26A\18N\12W\25O\33O\6D";

const char* comm_key()
{
    const char* configured = ini_get("security", "comm_key", "");
    return (configured && configured[0]) ? configured : kDefaultCommKey;
}

}  // namespace

//---------------------------------------------------------
// 分析指令：将命令和参数分离
//---------------------------------------------------------
void analyse_string(char* Comm, char* arg, int len)
{
    int p = 0, a = 0;

    while (Comm[p] && Comm[p] != ' ') p++;

    if (Comm[p] == ' ') {
        Comm[p] = 0;
        p++;

        while (Comm[p] && a < len - 1) {
            arg[a++] = Comm[p++];
        }
    }

    arg[a] = 0;
}

// 指令劈分：首个空格切分，arg 截到 len-1（与就地版同轨）；无空格时 arg 空、
// comm 原样。
void analyse_string(std::string& comm, std::string& arg, size_t len)
{
    size_t p = comm.find(' ');
    if (p == std::string::npos) {
        arg.clear();
        return;
    }

    arg = comm.substr(p + 1);
    if (len == 0)
        arg.clear();
    else if (arg.size() > len - 1)
        arg.resize(len - 1);
    comm.resize(p);
}

//---------------------------------------------------------
// 解析 key=value 参数
//---------------------------------------------------------
char* get_value(const char* cmd_str, const char* keyword, char* pValue,
                int nValueLen)
{
    char szKeyWord[80];
    char* pKey;
    int nCopyLen;

    pValue[0] = 0;

    snprintf(szKeyWord, 80, "&%s=", keyword);
    pKey = const_cast<char*>(strstr(cmd_str, szKeyWord));

    if (!pKey) return pValue;

    pKey += strlen(szKeyWord);

    nCopyLen = static_cast<int>(strchr(pKey, '&') - pKey);

    if (nCopyLen <= 0) return pValue;

    if (nCopyLen > nValueLen - 1) nCopyLen = nValueLen - 1;

    strncpy(pValue, pKey, nCopyLen)[nCopyLen] = 0;

    return pValue;
}

//---------------------------------------------------------
// 定宽字段装配：按字段宽度截尾拷贝
//---------------------------------------------------------
std::string truncated_copy(const char* src, size_t max_len)
{
    if (!src) return {};
    std::string out(src);
    if (out.size() > max_len) out.resize(max_len);
    return out;
}

//---------------------------------------------------------
// 格式化 snprintf（标准函数封装，返回 char*）
//---------------------------------------------------------
char* snprintf(char* buf, int len, _Printf_format_string_ const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, len, fmt, ap);
    va_end(ap);
    return buf;
}

//---------------------------------------------------------
// 译码（自逆：编解码同一变换，收发两侧用同一密钥）
//---------------------------------------------------------
char* decode_str(char* msg)
{
    int p = 0, t = 0;
    const char* decode = comm_key();

    int len = static_cast<int>(strlen(decode));
    while (msg[p]) {
        if (msg[p] != ' ' && msg[p] != '\n' && msg[p] != '\t') {
            msg[p] ^= decode[t];
            if (msg[p] == '\t') msg[p] = '\t' ^ decode[t];
            if (msg[p] == '\n') msg[p] = '\n' ^ decode[t];
            if (msg[p] == ' ') msg[p] = ' ' ^ decode[t];
            if (msg[p] == 0) msg[p] = 0 ^ decode[t];
        }

        p++;
        t++;
        if (t >= len) t = 0;
    }
    return msg;
}

void normalize_password(char* pass)
{
    if (!pass) return;
    char* w = pass;
    for (char* r = pass; *r; ++r) {
        if (*r != '\'') *w++ = *r;
    }
    *w = 0;
}

// ---------------------------------------------------------
// 路径：相对 → 绝对（按当前工作目录词法拼接，不触盘）
//---------------------------------------------------------
std::string absolute_path(const std::string& path)
{
    if (path.empty()) return path;
    // _fullpath 按 cwd 拼接并折掉 "."/".."，不检查文件存在性；
    // 失败（非法路径等）时原样返回，把报错留给后续调用点。
    char* resolved = _fullpath(nullptr, path.c_str(), 0);
    if (!resolved) return path;
    std::string out(resolved);
    free(resolved);
    return out;
}

int cc_strcmp(const char* str1, const char* str2)
{
    if (str1 == NULL) {
        return -1;
    }
    else if (str2 == NULL) {
        return 1;
    }
    else {
        return strcmp(str1, str2);
    }
}
