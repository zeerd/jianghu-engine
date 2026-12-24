/**
 * @file SystemMonitor.h
 * @brief 进程资源监控：独立线程周期采样 CPU / 内存 / 网络收发字节，
 *        环形保留最近 24 小时，按 30 个等宽时间桶对外提供 1h/12h/24h 视图。
 *
 * 数值口径与分桶语义见 docs/design/system-monitor.md：
 * - CPU：进程级（内核 + 用户）CPU 时间增量 / 采样间隔 / 逻辑处理器数；
 * - 内存：工作集与私有提交字节的瞬时值；
 * - 带宽：网络层在收发完成点累加字节，采样时取区间增量换算为每秒速率。
 */
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

// 采样周期、历史窗口与查询桶数
constexpr int SYSTEM_SAMPLE_INTERVAL_SEC = 60;
constexpr int SYSTEM_HISTORY_SEC         = 24 * 3600;
constexpr int SYSTEM_BUCKET_COUNT        = 30;
constexpr int SYSTEM_MAX_SAMPLES
    = SYSTEM_HISTORY_SEC / SYSTEM_SAMPLE_INTERVAL_SEC + 1;

// 一次采样：时间戳是本次统计区间的结束时刻（Unix 毫秒）
struct SystemSample {
    int64_t timestamp_ms   = 0;
    double cpu_percent     = 0.0;
    uint64_t mem_bytes     = 0;
    uint64_t private_bytes = 0;
    uint64_t sent_bytes    = 0;    // 区间内发送字节
    uint64_t recv_bytes    = 0;    // 区间内接收字节
    double elapsed_sec     = 0.0;  // 距上次采样的实际间隔
};

// 查询结果中的一个时间桶；空桶 n=0，其余数值均为 0
struct SystemBucket {
    int64_t start_ts     = 0;    // 桶起始时刻（Unix 秒），桶覆盖 (start, end]
    double cpu_percent   = 0.0;  // 按采样间隔加权的平均 CPU 占用（%）
    double mem_bytes     = 0.0;  // 平均工作集（字节）
    double private_bytes = 0.0;  // 平均私有提交（字节）
    double sent_bps      = 0.0;  // 平均发送速率（字节/秒）
    double recv_bps      = 0.0;  // 平均接收速率（字节/秒）
    uint64_t sent_bytes  = 0;    // 桶内发送字节总数
    uint64_t recv_bytes  = 0;    // 桶内接收字节总数
    int n                = 0;    // 桶内样本数
};

// 操作系统指标读取口：生产装配 Win32 实现，可替换为其它指标源
struct ProcessSnapshot {
    uint64_t cpu_time_100ns = 0;  // 进程累计 CPU 时间（100ns）
    uint64_t mem_bytes      = 0;  // 工作集字节
    uint64_t private_bytes  = 0;  // 私有提交字节
};

class ISystemMetricsSource {
public:
    virtual ~ISystemMetricsSource()        = default;
    virtual int64_t now_ms()               = 0;  // 墙钟 Unix 毫秒
    virtual ProcessSnapshot read()         = 0;  // 当前进程累计 CPU 与内存
    virtual unsigned int processor_count() = 0;  // 逻辑处理器数
};

// 区间 CPU 占用百分比：delta_cpu_100ns 为区间 CPU 时间增量
double compute_cpu_percent(uint64_t delta_cpu_100ns, double elapsed_sec,
                           unsigned int processor_count);

// 解析查询跨度："1h" / "12h" / "24h" → 秒；其余返回 -1
int64_t parse_system_span(const char* span);

// 在给定样本上按跨度分 30 桶聚合（now_ms 为 Unix 毫秒）
std::vector<SystemBucket> aggregate_system_span(
    const std::deque<SystemSample>& samples, int64_t now_ms, int span_sec);

// 监控器本体：采样线程 + 环形样本 + 收发字节计数
class CSystemMonitor {
public:
    explicit CSystemMonitor(std::unique_ptr<ISystemMetricsSource> source);
    ~CSystemMonitor();

    CSystemMonitor(const CSystemMonitor&)            = delete;
    CSystemMonitor& operator=(const CSystemMonitor&) = delete;

    // 启动/停止采样线程（可重复调用）
    void start();
    void stop();

    // 网络完成点的字节计数（任意线程调用）
    void add_sent_bytes(uint64_t bytes);
    void add_recv_bytes(uint64_t bytes);

    // 取一拍：首次调用只建立基线不落样本；样本最多保留 24 小时
    void sample_once();

    // 按跨度聚合最近 30 桶（空桶 n=0）
    std::vector<SystemBucket> query(int span_sec) const;

private:
    void thread_main();

    std::unique_ptr<ISystemMetricsSource> m_source;
    std::thread m_thread;
    std::atomic<bool> m_stop{false};
    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::deque<SystemSample> m_samples;
    bool m_has_prev = false;
    ProcessSnapshot m_prev;
    int64_t m_prev_wall_ms = 0;
    std::atomic<uint64_t> m_sent_bytes{0};
    std::atomic<uint64_t> m_recv_bytes{0};
};

// 全局实例与生命周期入口（main 在 init_game 成功后启动、窗口销毁时停止）
CSystemMonitor& system_monitor();
void system_monitor_start();
void system_monitor_stop();
