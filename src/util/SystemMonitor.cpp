/**
 * @file SystemMonitor.cpp
 * @brief 系统监控实现：Win32 指标读取、采样线程、24 小时环形样本与分桶聚合。
 */

#include "SystemMonitor.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <psapi.h>

#include <chrono>

#include "ExceptionGuard.h"
#include "Logger.h"

#pragma comment(lib, "psapi.lib")

namespace {

// Win32 指标源：进程级 CPU 时间、工作集/私有提交与墙钟时间
class CWin32MetricsSource : public ISystemMetricsSource {
public:
    int64_t now_ms() override
    {
        using namespace std::chrono;
        return duration_cast<milliseconds>(
                   system_clock::now().time_since_epoch())
            .count();
    }

    ProcessSnapshot read() override
    {
        ProcessSnapshot snapshot;
        FILETIME create_time, exit_time, kernel_time, user_time;
        if (GetProcessTimes(GetCurrentProcess(), &create_time, &exit_time,
                            &kernel_time, &user_time)) {
            snapshot.cpu_time_100ns
                = filetime_to_u64(kernel_time) + filetime_to_u64(user_time);
        }

        PROCESS_MEMORY_COUNTERS_EX counters{};
        counters.cb = sizeof(counters);
        if (GetProcessMemoryInfo(
                GetCurrentProcess(),
                reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                sizeof(counters))) {
            snapshot.mem_bytes     = counters.WorkingSetSize;
            snapshot.private_bytes = counters.PrivateUsage;
        }
        return snapshot;
    }

    unsigned int processor_count() override
    {
        const unsigned int count = std::thread::hardware_concurrency();
        return count > 0 ? count : 1u;
    }

private:
    static uint64_t filetime_to_u64(const FILETIME& ft)
    {
        ULARGE_INTEGER value;
        value.LowPart  = ft.dwLowDateTime;
        value.HighPart = ft.dwHighDateTime;
        return value.QuadPart;
    }
};

}  // namespace

double compute_cpu_percent(uint64_t delta_cpu_100ns, double elapsed_sec,
                           unsigned int processor_count)
{
    if (elapsed_sec <= 0.0) return 0.0;
    if (processor_count == 0) processor_count = 1u;
    const double cpu_sec = static_cast<double>(delta_cpu_100ns) / 1e7;
    return cpu_sec / (elapsed_sec * processor_count) * 100.0;
}

int64_t parse_system_span(const char* span)
{
    if (!span) return -1;
    if (_stricmp(span, "1h") == 0) return 3600;
    if (_stricmp(span, "12h") == 0) return 12 * 3600;
    if (_stricmp(span, "24h") == 0) return 24 * 3600;
    return -1;
}

std::vector<SystemBucket> aggregate_system_span(
    const std::deque<SystemSample>& samples, int64_t now_ms, int span_sec)
{
    if (span_sec <= 0) return {};
    std::vector<SystemBucket> buckets(SYSTEM_BUCKET_COUNT);
    const int64_t span_ms      = static_cast<int64_t>(span_sec) * 1000;
    const int64_t bucket_ms    = span_ms / SYSTEM_BUCKET_COUNT;
    const int64_t window_start = now_ms - span_ms;
    if (bucket_ms <= 0) return buckets;

    struct Accumulator {
        double cpu_weighted = 0.0;
        double elapsed_sum  = 0.0;
        uint64_t mem_sum    = 0;
        uint64_t priv_sum   = 0;
        uint64_t sent_sum   = 0;
        uint64_t recv_sum   = 0;
        int n               = 0;
    };
    std::vector<Accumulator> acc(SYSTEM_BUCKET_COUNT);

    for (const SystemSample& sample : samples) {
        // 窗口取 (window_start, now_ms]：样本时刻为本次统计区间的终点
        if (sample.timestamp_ms <= window_start) continue;
        if (sample.timestamp_ms > now_ms) continue;
        const int64_t offset = sample.timestamp_ms - window_start - 1;
        const int idx        = static_cast<int>(offset / bucket_ms);
        if (idx < 0 || idx >= SYSTEM_BUCKET_COUNT) continue;
        Accumulator& a = acc[idx];
        a.cpu_weighted += sample.cpu_percent * sample.elapsed_sec;
        a.elapsed_sum += sample.elapsed_sec;
        a.mem_sum += sample.mem_bytes;
        a.priv_sum += sample.private_bytes;
        a.sent_sum += sample.sent_bytes;
        a.recv_sum += sample.recv_bytes;
        a.n++;
    }

    for (int i = 0; i < SYSTEM_BUCKET_COUNT; i++) {
        SystemBucket& b      = buckets[i];
        const Accumulator& a = acc[i];
        b.start_ts
            = (window_start + static_cast<int64_t>(i) * bucket_ms) / 1000;
        b.n = a.n;
        if (a.n == 0) continue;
        b.mem_bytes     = static_cast<double>(a.mem_sum) / a.n;
        b.private_bytes = static_cast<double>(a.priv_sum) / a.n;
        b.sent_bytes    = a.sent_sum;
        b.recv_bytes    = a.recv_sum;
        if (a.elapsed_sum > 0.0) {
            b.cpu_percent = a.cpu_weighted / a.elapsed_sum;
            b.sent_bps    = static_cast<double>(a.sent_sum) / a.elapsed_sum;
            b.recv_bps    = static_cast<double>(a.recv_sum) / a.elapsed_sum;
        }
    }
    return buckets;
}

CSystemMonitor::CSystemMonitor(std::unique_ptr<ISystemMetricsSource> source)
    : m_source(std::move(source))
{
}

CSystemMonitor::~CSystemMonitor() { stop(); }

void CSystemMonitor::start()
{
    if (m_thread.joinable()) return;
    m_stop   = false;
    m_thread = std::thread(&CSystemMonitor::thread_main, this);
}

void CSystemMonitor::stop()
{
    if (!m_thread.joinable()) return;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
    }
    m_cv.notify_all();
    m_thread.join();
}

void CSystemMonitor::add_sent_bytes(uint64_t bytes)
{
    m_sent_bytes.fetch_add(bytes, std::memory_order_relaxed);
}

void CSystemMonitor::add_recv_bytes(uint64_t bytes)
{
    m_recv_bytes.fetch_add(bytes, std::memory_order_relaxed);
}

void CSystemMonitor::sample_once()
{
    if (!m_source) return;
    const ProcessSnapshot cur = m_source->read();
    if (!m_has_prev) {
        m_prev         = cur;
        m_prev_wall_ms = m_source->now_ms();
        m_has_prev     = true;
        return;
    }

    SystemSample sample;
    sample.timestamp_ms      = m_source->now_ms();
    const int64_t elapsed_ms = sample.timestamp_ms - m_prev_wall_ms;
    sample.elapsed_sec       = elapsed_ms > 0 ? elapsed_ms / 1000.0 : 0.0;
    const uint64_t cpu_delta = cur.cpu_time_100ns >= m_prev.cpu_time_100ns
                                   ? cur.cpu_time_100ns - m_prev.cpu_time_100ns
                                   : 0;
    sample.cpu_percent   = compute_cpu_percent(cpu_delta, sample.elapsed_sec,
                                               m_source->processor_count());
    sample.mem_bytes     = cur.mem_bytes;
    sample.private_bytes = cur.private_bytes;
    sample.sent_bytes    = m_sent_bytes.exchange(0, std::memory_order_relaxed);
    sample.recv_bytes    = m_recv_bytes.exchange(0, std::memory_order_relaxed);

    m_prev         = cur;
    m_prev_wall_ms = sample.timestamp_ms;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_samples.push_back(sample);
        while (m_samples.size() > SYSTEM_MAX_SAMPLES) m_samples.pop_front();
    }
}

void CSystemMonitor::thread_main()
{
    guard_scope("system_monitor.prime", [&] { sample_once(); });
    while (true) {
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            if (m_cv.wait_for(lock,
                              std::chrono::seconds(SYSTEM_SAMPLE_INTERVAL_SEC),
                              [this] { return m_stop.load(); })) {
                break;
            }
        }
        guard_scope("system_monitor.sample", [&] { sample_once(); });
    }
}

std::vector<SystemBucket> CSystemMonitor::query(int span_sec) const
{
    if (!m_source || span_sec <= 0) return {};
    const int64_t now_ms = m_source->now_ms();
    std::lock_guard<std::mutex> lock(m_mutex);
    return aggregate_system_span(m_samples, now_ms, span_sec);
}

CSystemMonitor& system_monitor()
{
    static CSystemMonitor monitor(std::make_unique<CWin32MetricsSource>());
    return monitor;
}

void system_monitor_start()
{
    system_monitor().start();
    LOG_INFO("system_monitor: enabled (interval=%ds, history=%dh, buckets=%d)",
             SYSTEM_SAMPLE_INTERVAL_SEC, SYSTEM_HISTORY_SEC / 3600,
             SYSTEM_BUCKET_COUNT);
}

void system_monitor_stop() { system_monitor().stop(); }
