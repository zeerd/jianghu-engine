#include <algorithm>
#include <mutex>
#include "../engine/HeartBeat.h"
#include "Container.h"
#include "GameSvr.h"
#include "GateClient.h"
#include "GateRecvDispatch.h"
#include "Global.h"
#include "NetCompletion.h"
#include "ServerSockHandler.h"
#include "../util/ExceptionGuard.h"
#include "../util/SystemMonitor.h"

bool g_terminated = false;

SOCKET g_ssock = INVALID_SOCKET;
SOCKADDR_IN g_saddr;

SOCKET g_csock = INVALID_SOCKET;
SOCKADDR_IN g_caddr;

SOCKET g_clsock = INVALID_SOCKET;
SOCKADDR_IN g_claddr;

std::list<CGateInfo*> g_gate_list;
std::mutex g_gate_list_mutex;

extern void on_offline(long objectid);
extern bool splite_command_parse(long userid, char* Comm, int len);
void call_heart_beat();
void user_command_loop();

DWORD WINAPI server_worker_thread(LPVOID CompletionPortID)
{
    DWORD dwBytesTransferred;
    ULONG_PTR ulCompletionKey;
    LPOVERLAPPED lpOverlapped;

    while (true) {
        // 检查返回值：失败时若 lpOverlapped 为 NULL 则跳过，避免解引用无效指针
        bool ok = GetQueuedCompletionStatus(
            (HANDLE)CompletionPortID, &dwBytesTransferred, &ulCompletionKey,
            &lpOverlapped, INFINITE);

        if (g_terminated) return 0;

        const bool hasOverlapped = lpOverlapped != NULL;
        const int ovFlag
            = hasOverlapped
                  ? reinterpret_cast<LPOVERLAPPEDEX>(lpOverlapped)->nOvFlag
                  : 0;

        switch (classify_completion(ok, hasOverlapped, dwBytesTransferred,
                                    ulCompletionKey, ovFlag)) {
            // 关停信号
            case WorkerAction::Exit:
                return 0;

            // 无效或未知完成包，跳过
            case WorkerAction::Skip:
                continue;

            // accept 完成：创建新连接并重新预投
            case WorkerAction::Accept:
                guard_scope("iocp.accept", [&] {
                    handle_accept_completion(
                        reinterpret_cast<LPACCEPTOVERLAPPED>(lpOverlapped));
                });
                continue;

            // 发送完成：释放缓冲与引用，恢复发送通道并继续队列
            case WorkerAction::SendDone: {
                system_monitor().add_sent_bytes(dwBytesTransferred);
                LPOVERLAPPEDSEND sendBuf
                    = reinterpret_cast<LPOVERLAPPEDSEND>(lpOverlapped);
                CGateInfo* gate_info
                    = reinterpret_cast<CGateInfo*>(ulCompletionKey);
                CGateInfo* gate = sendBuf->gate ? sendBuf->gate : gate_info;

                delete[] sendBuf->DataBuf.buf;
                delete sendBuf;

                InterlockedExchange(&gate->m_do_sending, 0);  // 释放发送通道
                // 单个完成包抛异常只丢它自己：release 留在护栏外，本次发送的
                // 引用必须归还，否则 gate 永不回收
                guard_scope("iocp.send_done", [&] { gate->try_send_next(); });
                gate->release();  // 释放本次发送的引用
                continue;
            }

            // 接收完成
            case WorkerAction::RecvDone: {
                CGateInfo* gate_info
                    = reinterpret_cast<CGateInfo*>(ulCompletionKey);

                // 断开：统一关闭路径，不再 re-arm，释放本次 recv 的引用
                if (dwBytesTransferred == 0) {
                    LOG_INFO("对端关闭连接(recv=0): player=%d",
                             gate_info->m_player);
                    gate_info->close_connection();
                    gate_info->release();
                    continue;
                }

                // 对端 IP 随登录消息一起入队；分发与 re-arm 是本包的全部工作，
                // 抛异常只丢这个包（提前结束用 return，语义等同原 continue）
                guard_scope("iocp.recv_done", [&] {
                    char peerIp[INET_ADDRSTRLEN] = "";
                    struct sockaddr_in sa;
                    int saLen = sizeof(sa);
                    if (getpeername(gate_info->m_sock,
                                    reinterpret_cast<struct sockaddr*>(&sa),
                                    &saLen)
                        == 0) {
                        inet_ntop(AF_INET, &sa.sin_addr, peerIp,
                                  sizeof(peerIp));
                    }

                    if (dispatch_gate_recv(gate_info, dwBytesTransferred,
                                           peerIp)
                        == RecvAction::release) {
                        gate_info->release();
                        return;
                    }

                    // re-arm 接收：成功则引用转移给新
                    // recv（保持持有）；失败则释放
                    if (gate_info->recv() == SOCKET_ERROR
                        && WSAGetLastError() != ERROR_IO_PENDING) {
                        LOG_INFO("Recv投递失败断开: player=%d",
                                 gate_info->m_player);
                        LOG_ERROR("WSARecv() failed");
                        gate_info->close_connection();
                        gate_info->release();
                    }
                });
                continue;
            }
        }
    }

    return 0;
}

CGateInfo* OnDeleteGate[1024];

void process_user_message()
{
    int dcount = 0;

    {
        // 遍历与状态改写持列表锁，避免与 worker 线程的增删冲突
        std::unique_lock<std::mutex> list_lock(g_gate_list_mutex);
        if (!g_gate_list.empty()) {
            memset(OnDeleteGate, 0x0, sizeof(CGateInfo*) * 1024);

            for (auto* gate_info : g_gate_list) {
                if (gate_info) {  // 处理每个客户端的消息
                    _LPTRECVBUFF lpRecvBuff = reinterpret_cast<_LPTRECVBUFF>(
                        gate_info->m_recv_buff_q.pop_q());

                    while (lpRecvBuff)  // 存在消息
                    {
                        // 单条消息处理抛异常只丢这条：异常若冲出本循环，该连接
                        // 剩余消息滞留、delete 被跳过即消息体泄漏
                        guard_scope("process_user_message.msg", [&] {
                            switch (lpRecvBuff->type) {
                                case RECV_MSG_LOGIN: {
                                    bool logging_in = false;
                                    {
                                        std::lock_guard<std::recursive_mutex>
                                            lock(gate_info->m_cs);
                                        logging_in = gate_info->m_login
                                                     == GATE_LOGIN_LOGGING_IN;
                                    }
                                    if (logging_in) {
                                        // 登录含 verify_user/load_from_server/
                                        // save 的 DB 往返：移出列表锁与 m_cs——
                                        // 慢 DB 不得冻结 worker 的 accept 与该
                                        // 连接收包。期间 gate 仍留在列表（列表
                                        // 引用保活），摘除只发生在本函数收尾段
                                        list_lock.unlock();
                                        bool ok = false;
                                        // 护栏兜在 unlock 与 lock 之间：异常若
                                        // 停在这里，后续迭代将在无锁下遍历列表
                                        guard_scope(
                                            "process_user_message.login", [&] {
                                                ok = on_login(
                                                    gate_info->m_handle,
                                                    gate_info->m_sock,
                                                    lpRecvBuff->szData);
                                            });
                                        // 异常等同登录失败，仍要断开该连接；
                                        // close_client 需在未持列表锁时调用
                                        if (!ok) {
                                            guard_scope(
                                                "process_user_message.close",
                                                [&] {
                                                    close_client(
                                                        gate_info->m_handle);
                                                });
                                        }
                                        list_lock.lock();
                                    }
                                } break;
                                case RECV_MSG_COMMAND: {
                                    std::lock_guard<std::recursive_mutex> lock(
                                        gate_info->m_cs);
                                    if (gate_info->m_login
                                        == GATE_LOGIN_NORMAL) {
                                        int32_t player = gate_info->m_player;
                                        splite_command_parse(player,
                                                             lpRecvBuff->szData,
                                                             lpRecvBuff->len);
                                    }
                                } break;
                                case RECV_MSG_EXIT: {
                                    std::lock_guard<std::recursive_mutex> lock(
                                        gate_info->m_cs);
                                    if (gate_info->m_login
                                        > GATE_LOGIN_PENDING_DELETE) {
                                        int32_t player = gate_info->m_player;
                                        gate_info->m_login
                                            = GATE_LOGIN_PENDING_DELETE;

                                        if (player) on_offline(player);

                                        if (dcount < 1024) {
                                            OnDeleteGate[dcount] = gate_info;
                                            gate_info->m_login
                                                = GATE_LOGIN_SCHEDULED_DELETE;
                                            dcount++;
                                        }
                                    }
                                } break;
                            }
                        });
                        // 消息体的释放在护栏之外：无论上文成败都必须回收
                        delete lpRecvBuff;
                        lpRecvBuff = NULL;
                        lpRecvBuff = reinterpret_cast<_LPTRECVBUFF>(
                            gate_info->m_recv_buff_q.pop_q());
                    }

                    {
                        std::lock_guard<std::recursive_mutex> lock(
                            gate_info->m_cs);
                        if (gate_info->m_login == GATE_LOGIN_PENDING_DELETE
                            && dcount < 1024) {
                            gate_info->m_login   = GATE_LOGIN_SCHEDULED_DELETE;
                            OnDeleteGate[dcount] = gate_info;
                            dcount++;
                        }
                    }
                }
            }  // for
        }
    }  // 列表锁释放

    // 删除所有待删除的对象
    flush_destruct_list();

    // 释放待删除连接：持锁从列表摘除，锁外释放列表引用
    // （IO 引用归零后才真正 delete）
    if (dcount > 0) {
        {
            std::lock_guard<std::mutex> lock(g_gate_list_mutex);
            for (int i = 0; i < dcount; i++) {
                auto it = std::find(g_gate_list.begin(), g_gate_list.end(),
                                    OnDeleteGate[i]);
                if (it != g_gate_list.end()) {
                    g_gate_list.erase(it);
                }
            }
        }
        for (int i = 0; i < dcount; i++) {
            OnDeleteGate[i]->release();
            OnDeleteGate[i] = NULL;
        }
    }
}

DWORD WINAPI main_worker_thread(LPVOID lpParameter)
{
    static ULONGLONG last_tick = GetTickCount64();

    while (true) {
        if (g_terminated) {
            exit_game();
            dis_connect_database();
            return 0;
        }
        // 线程入口兜底：L2 已按 item 隔离，这里接住的是循环骨架自身
        // （容器遍历、锁、时间片）漏出的异常——异常若冲出线程函数，
        // std::terminate 会带走整个进程
        guard_scope("main_worker_thread", [&] {
            process_user_message();
            user_command_loop();

            if (GetTickCount64() - last_tick >= 1000) {
                last_tick = GetTickCount64();
                call_heart_beat();
            }
        });

        Sleep(1);  // sleep 1 ms
    }
}
