/**
 * @file IClientObject.cpp
 * @brief IClientObject 的共享序列化辅助：格式化追加、DOWNOBJECT 公共段
 * 与下发流程。
 */

#include "IClientObject.h"

#include <cstdarg>
#include <cstdio>

#include "Char.h"
#include "Container.h"

void append_info(std::string& out, _Printf_format_string_ const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);

    va_list probe;
    va_copy(probe, args);
    const int needed = vsnprintf(nullptr, 0, fmt, probe);
    va_end(probe);

    if (needed > 0) {
        const size_t old = out.size();
        // 先按实际长度扩容并多留 1 字节给结尾 NUL，写完再收回该字节
        out.resize(old + static_cast<size_t>(needed) + 1);
        vsnprintf(&out[old], static_cast<size_t>(needed) + 1, fmt, args);
        out.resize(old + static_cast<size_t>(needed));
    }

    va_end(args);
}

void append_base_fields(CContainer* self, std::string& out)
{
    append_info(out,
                "N=%s&I=%s&P=" MAPPING_VALUE_FMT "&a=" MAPPING_VALUE_FMT
                "&U=%d&W=" MAPPING_VALUE_FMT "&",
                self->name(), self->id(), self->query("icon"),
                self->query_amount(), self->query_attr(CMainObject::UPDATE),
                self->weight());
}

void download_object(CContainer* obj, CChar* to)
{
    auto* client = dynamic_cast<IClientObject*>(obj);
    if (!client || !to) return;

    std::string msg;
    append_info(msg, "&C=%d&O=%d&", DOWNOBJECT, obj->object_id());
    client->get_info(to, msg);

    if (msg.size() >= kMaxProtoMsg) {
        LOG_WARN("DOWNOBJECT 超长截断：obj=%s size=%d", obj->name(1),
                 static_cast<int>(msg.size()));
        msg.resize(kMaxProtoMsg - 1);
    }

    to->send_command(msg.c_str(), SEND_WAIT_BUFFERED);
}
