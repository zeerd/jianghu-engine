/**
 * @file IClientObject.h
 * @brief 客户端序列化接口 — 可向客户端发送自身数据的对象。
 */

#pragma once

#include <sal.h>

#include <cstddef>
#include <cstdint>
#include <string>

class CChar;
class CContainer;

/**
 * 单条协议消息的长度上限：与 CUser::send_command 的接收缓冲对齐。
 * 拼装侧不受此限（std::string 自然增长），下发侧按它收口——超限即截断
 * 并告警，避免发送缓冲静默砍断报文。
 */
constexpr size_t kMaxProtoMsg = 1024;

/**
 * @brief 客户端序列化接口。
 *
 * 实现者：CChar、CItem、CRoom。
 * 调用方：CmdStandardLife.cpp、ContainerMove.cpp、Lua 脚本。
 */
class IClientObject {
public:
    virtual ~IClientObject() = default;

    /**
     * @brief 向客户端发送完整物件数据。
     * @param me  接收数据的玩家
     */
    virtual void download(CChar* me) = 0;

    /**
     * @brief 将物件属性序列化到字符串。
     *
     * 各实现先调 append_base_fields 写公共段，再按字段归属表追加本类型
     * 专属字段（见 docs/protocol.md §6.5）。
     *
     * @param me  请求查看的玩家（可为 null：观察者相关字段按无观察者省略）
     * @param out 输出串（追加模式）
     */
    virtual void get_info(CChar* me, std::string& out) = 0;

    /**
     * @brief 玩家查看此物件时的响应。
     * @param me  查看者
     * @return 非零表示已处理（不再显示默认菜单）
     */
    virtual int do_look(CChar* me) = 0;

    /**
     * @brief 向客户端发送协议命令。
     * @param msg   协议字符串
     * @param wait  发送等待模式
     */
    virtual void send_command(const char* msg, int wait = 0) = 0;
    /**
     * 当前是否真有可接收 send_command 数据的客户端连接。
     *
     * 这是「投递能力」而非身份判断：默认 false（send_command 的空实现方
     * 保持默认），由真正持有连接的子类覆写。调用方据此决定是否值得先拼装
     * 消息——否则投递必然是空操作。
     */
    virtual bool has_client() { return false; }
};

/**
 * @brief 向输出串追加一段格式化文本。
 *
 * 按格式化结果的实际长度增长，不设字段级上限；截断只发生在下发收口处
 * （kMaxProtoMsg）。
 */
void append_info(std::string& out, _Printf_format_string_ const char* fmt, ...);

/**
 * @brief DOWNOBJECT 公共段：N/I/P/a/U/W。
 *
 * 所有 get_info 实现的首段；类型专属字段与 l=/t= 由各实现按协议顺序
 * 自行追加（字段归属见 docs/protocol.md §6.5）。
 *
 * @param self 序列化主体（各实现均为 CContainer）
 */
void append_base_fields(CContainer* self, std::string& out);

/**
 * @brief 下发 DOWNOBJECT：拼装 obj 的信息串，按 kMaxProtoMsg 收口后
 * 投递给观看者。三个 download 实现共用此流程。
 *
 * @param obj 下载主体
 * @param to  接收方（null 时无操作）
 */
void download_object(CContainer* obj, CChar* to);
