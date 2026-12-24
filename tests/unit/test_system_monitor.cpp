// test_system_monitor.cpp — 系统资源监控：CPU 换算、跨度解析、分桶聚合、
// 24 小时环形保留、线程生命周期与 Lua 绑定 system_stats(span)
//
// 构建/运行：仓库根执行 .\run-unit-tests.ps1（唯一认可方式）
#include "pch.h"

#include "SystemMonitor.h"

#include <algorithm>
#include <deque>
#include <memory>

#include "test_bind_common.h"

namespace {

class FakeMetricsSource : public ISystemMetricsSource {
public:
    int64_t clock_ms   = 1000000000LL;
    uint64_t cpu_100ns = 0;
    uint64_t mem       = 0;
    uint64_t priv      = 0;
    unsigned int cpus  = 4;

    int64_t now_ms() override { return clock_ms; }

    ProcessSnapshot read() override
    {
        ProcessSnapshot snapshot;
        snapshot.cpu_time_100ns = cpu_100ns;
        snapshot.mem_bytes      = mem;
        snapshot.private_bytes  = priv;
        return snapshot;
    }

    unsigned int processor_count() override { return cpus; }
};

class StaticMetricsSource : public ISystemMetricsSource {
public:
    int64_t now_ms() override { return 1000000; }

    ProcessSnapshot read() override { return ProcessSnapshot(); }

    unsigned int processor_count() override { return 1; }
};

class SystemMonitorTest : public ::testing::Test {
protected:
    FakeMetricsSource* fake = nullptr;
    std::unique_ptr<CSystemMonitor> monitor;

    void SetUp() override
    {
        auto owned = std::make_unique<FakeMetricsSource>();
        fake       = owned.get();
        monitor    = std::make_unique<CSystemMonitor>(std::move(owned));
    }
};

void PushSample(std::deque<SystemSample>& samples, int64_t ts_ms,
                double elapsed_sec, double cpu, uint64_t mem, uint64_t sent)
{
    SystemSample sample;
    sample.timestamp_ms  = ts_ms;
    sample.elapsed_sec   = elapsed_sec;
    sample.cpu_percent   = cpu;
    sample.mem_bytes     = mem;
    sample.private_bytes = mem / 2;
    sample.sent_bytes    = sent;
    sample.recv_bytes    = sent * 2;
    samples.push_back(sample);
}

}  // namespace

TEST(SystemMonitorPure, ComputeCpuPercent)
{
    // 4 核、1 秒内用掉 2 秒 CPU → 50%
    EXPECT_DOUBLE_EQ(compute_cpu_percent(20000000ULL, 1.0, 4), 50.0);
    // 处理器数为 0 时按 1 核处理
    EXPECT_DOUBLE_EQ(compute_cpu_percent(10000000ULL, 1.0, 0), 100.0);
    // 间隔非正时不做除法
    EXPECT_DOUBLE_EQ(compute_cpu_percent(10000000ULL, 0.0, 4), 0.0);
    EXPECT_DOUBLE_EQ(compute_cpu_percent(10000000ULL, -1.0, 4), 0.0);
}

TEST(SystemMonitorPure, ParseSpan)
{
    EXPECT_EQ(parse_system_span("1h"), 3600);
    EXPECT_EQ(parse_system_span("12h"), 12 * 3600);
    EXPECT_EQ(parse_system_span("24h"), 24 * 3600);
    EXPECT_EQ(parse_system_span("24H"), 24 * 3600);
    EXPECT_EQ(parse_system_span("2h"), -1);
    EXPECT_EQ(parse_system_span(""), -1);
    EXPECT_EQ(parse_system_span(nullptr), -1);
}

TEST(SystemMonitorPure, AggregateWeightsByElapsedAndMapsSpanBuckets)
{
    const int64_t now_ms = 4000000000LL;
    std::deque<SystemSample> samples;

    // 1h 跨度：桶宽 120s，最后桶覆盖 (now-120s, now]
    PushSample(samples, now_ms - 60000, 30.0, 10.0, 100, 300);
    PushSample(samples, now_ms, 90.0, 30.0, 300, 900);
    // 窗口左端点上的样本属于前一区间，不参与本窗口
    PushSample(samples, now_ms - 3600000, 60.0, 99.0, 999, 999);

    const std::vector<SystemBucket> buckets
        = aggregate_system_span(samples, now_ms, 3600);
    ASSERT_EQ(buckets.size(), SYSTEM_BUCKET_COUNT);
    for (int i = 0; i < SYSTEM_BUCKET_COUNT - 1; i++) {
        EXPECT_EQ(buckets[i].n, 0) << i;
    }
    const SystemBucket& last = buckets[SYSTEM_BUCKET_COUNT - 1];
    EXPECT_EQ(last.n, 2);
    EXPECT_DOUBLE_EQ(last.cpu_percent, 25.0);
    EXPECT_DOUBLE_EQ(last.mem_bytes, 200.0);
    EXPECT_DOUBLE_EQ(last.private_bytes, 100.0);
    EXPECT_EQ(last.sent_bytes, 1200u);
    EXPECT_EQ(last.recv_bytes, 2400u);
    EXPECT_DOUBLE_EQ(last.sent_bps, 10.0);
    EXPECT_DOUBLE_EQ(last.recv_bps, 20.0);
    EXPECT_EQ(last.start_ts, (now_ms - 120000) / 1000);

    // 12h / 24h 跨度使用各自的桶宽，样本落在对应中段桶
    samples.clear();
    PushSample(samples, now_ms - 6 * 3600 * 1000 - 15000, 60.0, 2.0, 400, 0);
    const std::vector<SystemBucket> b12
        = aggregate_system_span(samples, now_ms, 12 * 3600);
    const std::vector<SystemBucket> b24
        = aggregate_system_span(samples, now_ms, 24 * 3600);
    ASSERT_EQ(b12.size(), 30u);
    ASSERT_EQ(b24.size(), 30u);
    EXPECT_EQ(b12[14].n, 1);
    EXPECT_EQ(b24[22].n, 1);
    EXPECT_DOUBLE_EQ(b12[14].mem_bytes, 400.0);
    EXPECT_DOUBLE_EQ(b24[22].cpu_percent, 2.0);

    // 非正跨度返回空结果
    EXPECT_TRUE(aggregate_system_span(samples, now_ms, 0).empty());
    EXPECT_TRUE(aggregate_system_span(samples, now_ms, -60).empty());
}

TEST_F(SystemMonitorTest, SamplePrimesThenRecordsIntervalDeltas)
{
    fake->clock_ms  = 1000000000LL;
    fake->cpu_100ns = 100000000ULL;  // 10s
    fake->mem       = 1000;
    fake->priv      = 500;

    // 首次采样只建基线
    monitor->sample_once();
    std::vector<SystemBucket> empty = monitor->query(3600);
    ASSERT_EQ(empty.size(), 30u);
    for (const SystemBucket& b : empty) EXPECT_EQ(b.n, 0);

    // 推进 60 秒：CPU +3 秒（4 核 → 1.25%），并产生收发字节
    fake->clock_ms += 60000;
    fake->cpu_100ns += 30000000ULL;
    fake->mem  = 2000;
    fake->priv = 1500;
    monitor->add_sent_bytes(600);
    monitor->add_recv_bytes(1200);
    monitor->sample_once();

    const std::vector<SystemBucket> buckets = monitor->query(3600);
    ASSERT_EQ(buckets.size(), 30u);
    for (int i = 0; i < 29; i++) EXPECT_EQ(buckets[i].n, 0) << i;
    const SystemBucket& last = buckets[29];
    EXPECT_EQ(last.n, 1);
    EXPECT_DOUBLE_EQ(last.cpu_percent, 1.25);
    EXPECT_DOUBLE_EQ(last.mem_bytes, 2000.0);
    EXPECT_DOUBLE_EQ(last.private_bytes, 1500.0);
    EXPECT_EQ(last.sent_bytes, 600u);
    EXPECT_EQ(last.recv_bytes, 1200u);
    EXPECT_DOUBLE_EQ(last.sent_bps, 10.0);
    EXPECT_DOUBLE_EQ(last.recv_bps, 20.0);
    // 末桶起点 = 查询时刻 - 桶宽（120s）
    EXPECT_EQ(last.start_ts, (fake->clock_ms - 120000) / 1000);

    // 再推进 60 秒：新区间没有收发字节，速率按两拍加权平均
    fake->clock_ms += 60000;
    fake->cpu_100ns += 30000000ULL;
    monitor->sample_once();
    const std::vector<SystemBucket> next = monitor->query(3600);
    EXPECT_EQ(next[29].n, 2);
    EXPECT_EQ(next[29].sent_bytes, 600u);
    EXPECT_DOUBLE_EQ(next[29].sent_bps, 5.0);
    EXPECT_DOUBLE_EQ(next[29].cpu_percent, 1.25);
}

TEST_F(SystemMonitorTest, RingKeepsFullDayInThirtyBuckets)
{
    fake->clock_ms = 1700000000000LL;
    fake->mem      = 100;
    fake->priv     = 50;
    fake->cpus     = 1;
    monitor->sample_once();  // 基线

    for (int i = 0; i < 1500; i++) {
        fake->clock_ms += 60000;
        fake->cpu_100ns += 6000000ULL;  // 0.6s / 60s / 1 核 = 1%
        monitor->sample_once();
    }

    const std::vector<SystemBucket> buckets = monitor->query(24 * 3600);
    ASSERT_EQ(buckets.size(), 30u);
    int total = 0;
    for (const SystemBucket& b : buckets) {
        EXPECT_EQ(b.n, 48);
        EXPECT_DOUBLE_EQ(b.cpu_percent, 1.0);
        total += b.n;
    }
    // 24h/60s = 1440 个样本，更早的已被环形淘汰
    EXPECT_EQ(total, 1440);

    const std::vector<SystemBucket> hour = monitor->query(3600);
    ASSERT_EQ(hour.size(), 30u);
    int hour_total = 0;
    for (const SystemBucket& b : hour) hour_total += b.n;
    EXPECT_EQ(hour_total, 60);
    EXPECT_EQ(hour[29].n, 2);

    EXPECT_TRUE(monitor->query(0).empty());
}

TEST(SystemMonitorLifecycle, StartAndStopAreRepeatable)
{
    CSystemMonitor monitor(std::make_unique<StaticMetricsSource>());
    monitor.start();
    monitor.start();  // 重复启动不产生第二个线程
    monitor.stop();
    monitor.stop();
    monitor.start();
    monitor.stop();

    // 手动驱动仍可采样与查询
    monitor.sample_once();
    monitor.sample_once();
    EXPECT_EQ(monitor.query(3600).size(), 30u);
}

TEST(SystemMonitorLifecycle, GlobalSingletonUsesWin32Source)
{
    system_monitor_start();
    system_monitor_stop();
    system_monitor().sample_once();
    const std::vector<SystemBucket> buckets = system_monitor().query(86400);
    EXPECT_EQ(buckets.size(), 30u);
}

TEST_F(BindTest, SystemStatsBindingReturnsThirtyBuckets)
{
    lua_getglobal(L, "system_stats");
    ASSERT_EQ(lua_type(L, -1), LUA_TFUNCTION);
    lua_pop(L, 1);

    const char* spans[] = {"1h", "12h", "24h"};
    for (const char* span : spans) {
        lua_pushstring(L, span);
        ASSERT_EQ(call(l_system_stats, 1), 1);
        ASSERT_TRUE(lua_istable(L, -1));
        EXPECT_EQ(lua_rawlen(L, -1), 30u);
        lua_pop(L, 1);
    }

    lua_pushstring(L, "1h");
    ASSERT_EQ(call(l_system_stats, 1), 1);
    lua_rawgeti(L, -1, 1);
    ASSERT_TRUE(lua_istable(L, -1));
    const char* fields[]
        = {"start_time", "cpu_pct",    "mem_bytes",  "priv_bytes", "sent_bps",
           "recv_bps",   "sent_bytes", "recv_bytes", "n"};
    for (const char* field : fields) {
        lua_getfield(L, -1, field);
        EXPECT_EQ(lua_type(L, -1), LUA_TNUMBER) << field;
        lua_pop(L, 1);
    }
    lua_pop(L, 2);
}

TEST_F(BindTest, SystemStatsBindingRejectsInvalidSpan)
{
    lua_pushstring(L, "2h");
    EXPECT_EQ(call(l_system_stats, 1), -1);
    EXPECT_EQ(call(l_system_stats, 0), -1);
}

TEST_F(BindTest, SystemStatsBindingCarriesRecordedSample)
{
    CSystemMonitor& monitor = system_monitor();
    monitor.stop();
    monitor.sample_once();  // 确保基线已建立
    monitor.add_sent_bytes(4321);
    monitor.add_recv_bytes(8765);
    monitor.sample_once();  // 本拍携带收发字节

    lua_pushstring(L, "1h");
    ASSERT_EQ(call(l_system_stats, 1), 1);
    ASSERT_TRUE(lua_istable(L, -1));
    ASSERT_EQ(lua_rawlen(L, -1), 30u);

    double sent_total = 0.0;
    double recv_total = 0.0;
    double mem_max    = 0.0;
    for (lua_Integer i = 1; i <= 30; i++) {
        lua_rawgeti(L, -1, i);
        lua_getfield(L, -1, "sent_bytes");
        sent_total += lua_tonumber(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, -1, "recv_bytes");
        recv_total += lua_tonumber(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, -1, "mem_bytes");
        mem_max = std::max(mem_max, static_cast<double>(lua_tonumber(L, -1)));
        lua_pop(L, 1);
        lua_pop(L, 1);
    }
    EXPECT_GE(sent_total, 4321.0);
    EXPECT_GE(recv_total, 8765.0);
    EXPECT_GT(mem_max, 0.0);
    lua_pop(L, 1);
}
