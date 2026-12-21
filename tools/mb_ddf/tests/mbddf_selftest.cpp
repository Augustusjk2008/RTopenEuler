// mbddf_selftest: functional checks of libMB_DDF.so on the RK1 board.
//
//   MB_DDF_SHM_NAME=/MB_DDF_SELFTEST mbddf_selftest --config FILE [--example FILE] [--verbose]
//
// Normally started by run_tests.sh. The test insists on a private shared-memory segment
// (MB_DDF_SHM_NAME) so that it never touches the segment of a running application.
// Child processes are this program re-executed with --role; they use only the public API.
#include "MB_DDF/DDS/Crc32.h"
#include "MB_DDF/DDS/DDSConfig.h"
#include "MB_DDF/DDS/DDSCore.h"
#include "MB_DDF/DDS/TopicRegistry.h"
#include "MB_DDF/Debug/Logger.h"
#include "MB_DDF/Timer/SystemTimer.h"
#include "MB_DDF/Tools/Version.h"
#include "test_util.h"

#include <atomic>
#include <cstdarg>
#include <functional>
#include <mutex>
#include <thread>

#include <sys/stat.h>

#ifndef MBDDF_EXPECTED_VERSION
#define MBDDF_EXPECTED_VERSION ""
#endif

namespace dds = MB_DDF::DDS;
using tu::now_ns;

static std::string g_config, g_example;
static bool g_verbose = false;
static std::vector<std::string> g_notes;

static void note(const char* fmt, ...) {
    char buf[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    g_notes.emplace_back(buf);
}

#define EXPECT(cond, ...)          \
    do {                           \
        if (!(cond)) {             \
            note(__VA_ARGS__);     \
            return false;          \
        }                          \
    } while (0)

static dds::DDSCore& core() { return dds::DDSCore::instance(); }

// Library errors that a test provokes on purpose are hidden; everything else stays visible.
struct QuietLog {
    QuietLog() { LOG_SET_LEVEL_OFF(); }
    ~QuietLog() { LOG_SET_LEVEL_WARN(); }
};

static bool publish_seq(const std::shared_ptr<dds::Publisher>& w, uint32_t seq, size_t size) {
    std::vector<uint8_t> b(size);
    tu::fill_payload(b.data(), size, seq, now_ns());
    return w->publish(b.data(), size);
}

static size_t msg_size(uint32_t seq) { return tu::kHeader + (seq * 37u) % 1009u; }  // 16..1024 bytes

// ------------------------------------------------------------------ child roles
static int role_main(int argc, char** argv) {
    const std::string role = argv[2];
    auto arg = [&](int i, long def) { return argc > i ? std::atol(argv[i]) : def; };
    if (!core().initialize_from_file(g_config)) return 3;

    if (role == "pub") {  // pub <topic> <count> <size>
        auto w = core().create_writer(argv[3]);
        if (!w) return 4;
        for (long i = 0; i < arg(4, 0); ++i)
            if (!publish_seq(w, uint32_t(i), size_t(arg(5, 64)))) return 5;
        return 0;
    }
    if (role == "sub") {  // sub <topic> <count> <size>: verify every message, in order
        auto r = core().create_reader(argv[3]);
        if (!r) return 4;
        std::printf("READY\n");
        std::fflush(stdout);
        const long count = arg(4, 0);
        std::vector<uint8_t> buf(65536);
        long got = 0, bad = 0;
        while (got < count) {
            const int32_t n = r->read_blocking(buf.data(), buf.size(), 10000000, false);
            if (n <= 0) break;
            tu::PayloadInfo info;
            if (!tu::check_payload(buf.data(), size_t(n), info) || info.seq != uint32_t(got) || size_t(n) != size_t(arg(5, 64))) ++bad;
            ++got;
        }
        std::printf("got=%ld bad=%ld skipped=%llu\n", got, bad, (unsigned long long)r->skipped_messages());
        return got == count && bad == 0 && r->skipped_messages() == 0 ? 0 : 1;
    }
    if (role == "hold-registry") {  // lock the in-segment registry mutex and die holding it
        const char* name = std::getenv("MB_DDF_SHM_NAME");
        const int fd = shm_open(name, O_RDWR, 0);
        struct stat st {};
        if (fd < 0 || fstat(fd, &st) != 0) return 6;
        void* base = mmap(nullptr, size_t(st.st_size), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (base == MAP_FAILED) return 7;
        auto* header = static_cast<dds::TopicRegistryHeader*>(base);
        if (pthread_mutex_lock(&header->registry_mutex) != 0) return 8;
        std::printf("READY\n");
        std::fflush(stdout);
        tu::sleep_ms(50);
        std::_Exit(9);  // no unlock, no destructors
    }
    if (role == "crc-pub") {  // crc-pub <topic> <count>: report the CRC implementation, then publish
        std::printf("IMPL=%s\n", dds::crc32_implementation_name(dds::crc32_implementation()));
        std::fflush(stdout);
        auto w = core().create_writer(argv[3]);
        if (!w) return 4;
        for (long i = 0; i < arg(4, 0); ++i)
            if (!publish_seq(w, uint32_t(i), msg_size(uint32_t(i)))) return 5;
        return 0;
    }
    if (role == "pub-forever") {  // publish until killed
        auto w = core().create_writer(argv[3]);
        if (!w) return 4;
        std::printf("READY\n");
        std::fflush(stdout);
        for (uint32_t i = 0;; ++i) publish_seq(w, i, size_t(arg(4, 1024)));
    }
    return 2;
}

// ------------------------------------------------------------------ tests
static bool t_config() {
    if (!g_example.empty()) {
        auto c = dds::DDSConfig::load(g_example);
        EXPECT(c, "cannot parse the example configuration %s", g_example.c_str());
        EXPECT(c->shared_memory_size == 128u << 20 && c->default_topic_ring_size == 1u << 20,
               "example configuration gives %zu / %zu bytes, expected 128 MiB / 1 MiB",
               c->shared_memory_size, c->default_topic_ring_size);
    }
    char path[] = "/tmp/mbddf-selftest-XXXXXX";
    const int fd = mkstemp(path);
    EXPECT(fd >= 0, "mkstemp failed: %s", std::strerror(errno));
    const char bad[] = "[dds]\nno_such_key = 1\n";
    const bool written = write(fd, bad, sizeof bad - 1) == ssize_t(sizeof bad - 1);
    close(fd);
    std::optional<dds::DDSConfig> c;
    {
        QuietLog quiet;
        c = dds::DDSConfig::load(path);
    }
    unlink(path);
    EXPECT(written && !c, "a configuration with an unknown key was accepted");
    return true;
}

static bool t_init() {
    EXPECT(core().initialize_from_file(g_config), "initialize_from_file(%s) failed", g_config.c_str());
    EXPECT(core().is_initialized(), "is_initialized() is false after initialization");
    auto cfg = core().configuration();
    EXPECT(cfg, "configuration() is empty");
    const std::string seg = std::string("/dev/shm") + std::getenv("MB_DDF_SHM_NAME");
    EXPECT(access(seg.c_str(), F_OK) == 0, "segment %s does not exist", seg.c_str());
    const auto v = MB_DDF::get_version();
    EXPECT(std::string(v) == MBDDF_EXPECTED_VERSION, "library version %.*s, expected %s",
           int(v.size()), v.data(), MBDDF_EXPECTED_VERSION);
    note("segment %s, %zu MiB, %zu KiB per topic", seg.c_str(), cfg->shared_memory_size >> 20,
         cfg->default_topic_ring_size >> 10);
    return true;
}

static bool t_order() {
    auto w = core().create_writer("selftest://order");
    auto r = core().create_reader("selftest://order");
    EXPECT(w && r, "cannot create writer/reader");
    const uint32_t n = 200;
    for (uint32_t i = 0; i < n; ++i) EXPECT(publish_seq(w, i, msg_size(i)), "publish %u failed", i);
    std::vector<uint8_t> buf(4096);
    for (uint32_t i = 0; i < n; ++i) {
        const size_t got = r->poll(buf.data(), buf.size(), false);
        tu::PayloadInfo info;
        EXPECT(got == msg_size(i), "message %u: %zu bytes, expected %zu", i, got, msg_size(i));
        EXPECT(tu::check_payload(buf.data(), got, info) && info.seq == i, "message %u: content or order wrong (seq %u)", i, info.seq);
    }
    EXPECT(r->poll(buf.data(), buf.size(), false) == 0, "an extra message was delivered");
    note("%u messages of 16..1024 bytes, in order, content verified", n);
    return true;
}

static bool t_latest() {
    auto w = core().create_writer("selftest://latest");
    auto r = core().create_reader("selftest://latest");
    EXPECT(w && r, "cannot create writer/reader");
    for (uint32_t i = 0; i < 10; ++i) publish_seq(w, i, 64);
    std::vector<uint8_t> buf(256);
    tu::PayloadInfo info;
    const size_t got = r->poll(buf.data(), buf.size(), true);
    EXPECT(got == 64 && tu::check_payload(buf.data(), got, info) && info.seq == 9, "latest read returned %zu bytes, seq %u (expected seq 9)", got, info.seq);
    return true;
}

static bool t_truncate() {
    auto w = core().create_writer("selftest://short");
    auto r = core().create_reader("selftest://short");
    EXPECT(w && r, "cannot create writer/reader");
    std::vector<uint8_t> msg(100), small(10);
    tu::fill_payload(msg.data(), msg.size(), 7);
    EXPECT(w->publish(msg.data(), msg.size()), "publish failed");
    const size_t got = r->poll(small.data(), small.size(), false);
    EXPECT(got == small.size() && std::memcmp(small.data(), msg.data(), small.size()) == 0,
           "a 100-byte message read into a 10-byte buffer returned %zu bytes", got);
    return true;
}

static bool t_checksum() {
    struct Case { const char* topic; bool writer_crc, reader_crc; };
    for (const Case& c : {Case{"selftest://crc-on", true, true}, Case{"selftest://crc-off", false, false},
                          Case{"selftest://crc-w", true, false}, Case{"selftest://crc-r", false, true}}) {
        auto r = core().create_reader(c.topic, c.reader_crc);
        auto w = core().create_publisher(c.topic, c.writer_crc);
        EXPECT(w && r, "%s: cannot create writer/reader", c.topic);
        EXPECT(publish_seq(w, 1, 200), "%s: publish failed", c.topic);
        std::vector<uint8_t> buf(512);
        tu::PayloadInfo info;
        const size_t got = r->poll(buf.data(), buf.size(), false);
        EXPECT(got == 200 && tu::check_payload(buf.data(), got, info),
               "%s (writer checksum %d, reader checksum %d): got %zu bytes", c.topic, c.writer_crc, c.reader_crc, got);
    }
    note("writer/reader checksum on/on, off/off, on/off, off/on all deliver");
    return true;
}

static bool t_blocking() {
    auto w = core().create_writer("selftest://block");
    auto r = core().create_reader("selftest://block");
    EXPECT(w && r, "cannot create writer/reader");
    std::vector<uint8_t> buf(256);
    uint64_t t0 = now_ns();
    int32_t n = r->read_blocking(buf.data(), buf.size(), 50000, false);
    const double waited = double(now_ns() - t0) / 1e6;
    EXPECT(n == 0 && waited >= 45 && waited < 1000, "empty topic: returned %d after %.1f ms (expected 0 after ~50 ms)", n, waited);
    std::thread late([&] {
        tu::sleep_ms(30);
        publish_seq(w, 3, 48);
    });
    t0 = now_ns();
    n = r->read_blocking(buf.data(), buf.size(), 2000000, false);
    const double woke = double(now_ns() - t0) / 1e6;
    late.join();
    EXPECT(n == 48, "blocking read returned %d (expected 48 bytes)", n);
    EXPECT(woke < 1000, "blocking read woke after %.1f ms", woke);
    note("times out after %.0f ms; wakes %.1f ms after a publish delayed by 30 ms", waited, woke);
    return true;
}

static bool t_zero_copy() {
    auto w = core().create_writer("selftest://zerocopy");
    auto r = core().create_reader("selftest://zerocopy");
    EXPECT(w && r, "cannot create writer/reader");
    std::vector<uint8_t> buf(1024);
    tu::PayloadInfo info;
    {
        auto m = w->begin_message(256);
        EXPECT(m.valid() && m.capacity() == 256, "begin_message(256): valid=%d capacity=%zu", m.valid(), m.capacity());
        tu::fill_payload(static_cast<uint8_t*>(m.data()), 100, 1);
        EXPECT(m.commit(100), "commit(100) failed");
    }
    size_t got = r->poll(buf.data(), buf.size(), false);
    EXPECT(got == 100 && tu::check_payload(buf.data(), got, info) && info.seq == 1, "committed message: %zu bytes, seq %u", got, info.seq);
    {
        auto m = w->begin_message(64);
        EXPECT(m.valid(), "second begin_message failed");
        m.cancel();
    }
    EXPECT(r->poll(buf.data(), buf.size(), false) == 0, "a cancelled message was delivered");
    EXPECT(w->publish_fill(128, [](void* p, size_t cap) {
               tu::fill_payload(static_cast<uint8_t*>(p), 64, 2);
               return cap >= 64 ? size_t(64) : size_t(0);
           }), "publish_fill failed");
    got = r->poll(buf.data(), buf.size(), false);
    EXPECT(got == 64 && tu::check_payload(buf.data(), got, info) && info.seq == 2, "publish_fill message: %zu bytes, seq %u", got, info.seq);
    return true;
}

static bool t_callback() {
    std::atomic<uint32_t> got{0}, bad{0};
    auto s = core().create_subscriber("selftest://callback", true, [&](const void* d, size_t n, uint64_t) {
        tu::PayloadInfo info;
        if (!tu::check_payload(static_cast<const uint8_t*>(d), n, info) || info.seq != got.load()) ++bad;
        ++got;
    });
    auto w = core().create_writer("selftest://callback");
    EXPECT(s && w, "cannot create subscriber/writer");
    const uint32_t n = 500;
    for (uint32_t i = 0; i < n; ++i) publish_seq(w, i, 64);
    for (int i = 0; i < 500 && got.load() < n; ++i) tu::sleep_ms(10);
    const uint64_t skipped = s->skipped_messages();
    s.reset();  // stops the worker thread
    EXPECT(got.load() == n && bad.load() == 0 && skipped == 0, "callback received %u of %u, %u wrong, %llu skipped",
           got.load(), n, bad.load(), (unsigned long long)skipped);
    note("%u messages through the callback thread, in order", n);
    return true;
}

static bool t_observer() {
    std::mutex mu;
    std::vector<uint64_t> seen;
    auto obs = core().create_observer("selftest://sequence", [&](const dds::LocalMessageView& v) {
        std::lock_guard<std::mutex> lock(mu);
        seen.push_back(v.sequence);
    });
    EXPECT(obs, "cannot create observer");
    std::vector<uint64_t> sent;
    for (uint32_t i = 0; i < 50; ++i) {
        const uint64_t seq = core().publish_and_get_sequence("selftest://sequence", &i, sizeof i);
        EXPECT(seq > 0, "publish_and_get_sequence returned 0");
        EXPECT(sent.empty() || seq > sent.back(), "sequence did not increase: %llu after %llu",
               (unsigned long long)seq, (unsigned long long)sent.back());
        sent.push_back(seq);
    }
    for (int i = 0; i < 300; ++i) {
        {
            std::lock_guard<std::mutex> lock(mu);
            if (seen.size() >= sent.size()) break;
        }
        tu::sleep_ms(10);
    }
    obs.reset();
    std::lock_guard<std::mutex> lock(mu);
    EXPECT(seen == sent, "observer saw %zu sequence numbers, %zu published (or in another order)", seen.size(), sent.size());
    return true;
}

static bool t_lapped() {
    auto w = core().create_writer("selftest://lapped");
    auto r = core().create_reader("selftest://lapped");
    EXPECT(w && r, "cannot create writer/reader");
    const uint32_t n = 1000;  // about 1 MB through a 256 KiB ring
    for (uint32_t i = 0; i < n; ++i) publish_seq(w, i, 1000);
    std::vector<uint8_t> buf(2048);
    tu::PayloadInfo info;
    size_t got = r->poll(buf.data(), buf.size(), false);
    EXPECT(got == 1000 && tu::check_payload(buf.data(), got, info), "first read after lapping returned %zu bytes", got);
    const uint32_t first = info.seq;
    uint32_t last = first, reads = 1;
    while ((got = r->poll(buf.data(), buf.size(), false)) > 0) {
        EXPECT(tu::check_payload(buf.data(), got, info) && info.seq == last + 1, "after seq %u came seq %u", last, info.seq);
        last = info.seq;
        ++reads;
    }
    const uint64_t skipped = r->skipped_messages();
    EXPECT(first > 0 && last == n - 1 && skipped == first, "first %u, last %u, skipped_messages %llu", first, last,
           (unsigned long long)skipped);
    note("oldest retained message %u, then %u in order to %u; skipped_messages = %llu", first, reads - 1, last,
         (unsigned long long)skipped);
    return true;
}

static bool t_limits() {
    auto w = core().create_writer("selftest://limits");
    EXPECT(w, "cannot create writer");
    std::vector<uint8_t> big(300u << 10);
    bool accepted;
    std::shared_ptr<dds::Publisher> long_name, no_scheme;
    const std::string name63 = "selftest://" + std::string(52, 'y');  // names are "domain://address", at most 63 bytes
    {
        QuietLog quiet;
        accepted = w->publish(big.data(), big.size());
        long_name = core().create_writer(name63 + "z");
        no_scheme = core().create_writer("selftest-no-scheme");
    }
    EXPECT(!accepted, "a 300 KiB message was accepted by a 256 KiB ring");
    EXPECT(!long_name, "a 64-byte topic name was accepted (limit is 63)");
    EXPECT(!no_scheme, "a topic name without \"://\" was accepted");
    auto ok_name = core().create_writer(name63);
    EXPECT(ok_name, "a 63-byte topic name was rejected");
    const auto topics = core().list_topics();
    auto has = [&](const char* t) {
        for (auto& x : topics)
            if (x.topic_name == t) return true;
        return false;
    };
    EXPECT(has("selftest://order") && has("selftest://limits"), "list_topics() misses created topics (%zu listed)", topics.size());
    note("%zu topics listed", topics.size());
    return true;
}

static bool t_cross_process() {
    auto r = core().create_reader("selftest://xproc");
    EXPECT(r, "cannot create reader");
    auto c = tu::spawn({"--config", g_config, "--role", "pub", "selftest://xproc", "800", "200"});
    std::vector<uint8_t> buf(4096);
    uint32_t got = 0, bad = 0;
    while (got < 800) {
        const int32_t n = r->read_blocking(buf.data(), buf.size(), 5000000, false);
        if (n <= 0) break;
        tu::PayloadInfo info;
        if (n != 200 || !tu::check_payload(buf.data(), size_t(n), info) || info.seq != got) ++bad;
        ++got;
    }
    const int rc = tu::wait_exit(c, 10000);
    EXPECT(rc == 0, "publisher process exited with %d", rc);
    EXPECT(got == 800 && bad == 0 && r->skipped_messages() == 0, "received %u of 800, %u wrong, %llu skipped", got, bad,
           (unsigned long long)r->skipped_messages());
    note("800 messages from another process, in order, content verified");
    return true;
}

static bool t_fan_out() {
    std::vector<tu::Child> subs;
    for (int i = 0; i < 3; ++i) subs.push_back(tu::spawn({"--config", g_config, "--role", "sub", "selftest://fanout", "800", "200"}));
    for (auto& c : subs) EXPECT(tu::wait_for(c, "READY", 15000), "a subscriber process did not start: %s", c.text.c_str());
    auto w = core().create_writer("selftest://fanout");
    EXPECT(w, "cannot create writer");
    for (uint32_t i = 0; i < 800; ++i) publish_seq(w, i, 200);
    int failed = 0;
    std::string detail;
    for (auto& c : subs) {
        const int rc = tu::wait_exit(c, 20000);
        if (rc != 0) ++failed;
        detail += c.text.substr(c.text.find("got=") == std::string::npos ? 0 : c.text.find("got="));
    }
    EXPECT(failed == 0, "%d of 3 subscriber processes failed: %s", failed, detail.c_str());
    note("3 subscriber processes each received all 800 messages in order");
    return true;
}

static bool t_registry_recovery() {
    auto c = tu::spawn({"--config", g_config, "--role", "hold-registry"});
    EXPECT(tu::wait_for(c, "READY", 15000), "helper did not lock the registry: %s", c.text.c_str());
    const int rc = tu::wait_exit(c, 5000);
    EXPECT(rc == 9, "helper exited with %d (expected 9)", rc);
    const uint64_t t0 = now_ns();
    std::shared_ptr<dds::Publisher> w;
    {
        QuietLog quiet;  // the library logs the EOWNERDEAD recovery
        w = core().create_writer("selftest://after-crash");
    }
    const double ms = double(now_ns() - t0) / 1e6;
    EXPECT(w, "creating a topic after the lock holder died failed");
    EXPECT(publish_seq(w, 1, 32), "publishing after recovery failed");
    note("a process died holding the registry lock; a new topic was created %.1f ms later", ms);
    return true;
}

static bool t_killed_publisher() {
    auto r = core().create_reader("selftest://killed");
    EXPECT(r, "cannot create reader");
    auto c = tu::spawn({"--config", g_config, "--role", "pub-forever", "selftest://killed", "1024"});
    EXPECT(tu::wait_for(c, "READY", 15000), "publisher process did not start: %s", c.text.c_str());
    tu::sleep_ms(200);
    kill(c.pid, SIGKILL);  // possibly while it holds the ring's write lock
    tu::wait_exit(c, 5000);
    auto w = core().create_writer("selftest://killed");
    EXPECT(w, "cannot create writer");
    bool published;
    {
        QuietLog quiet;
        published = publish_seq(w, 4000000000u, 64);
    }
    EXPECT(published, "publishing after the other publisher was killed failed");
    std::vector<uint8_t> buf(2048);
    tu::PayloadInfo info;
    const size_t got = r->poll(buf.data(), buf.size(), true);
    EXPECT(got == 64 && tu::check_payload(buf.data(), got, info) && info.seq == 4000000000u,
           "the reader did not get the new message (%zu bytes, seq %u)", got, info.seq);
    return true;
}

static bool t_lifecycle() {
    auto w = core().create_writer("selftest://lifecycle");
    EXPECT(w, "cannot create writer");
    core().shutdown();
    EXPECT(!core().is_initialized(), "still initialized after shutdown()");
    bool published;
    {
        QuietLog quiet;
        published = publish_seq(w, 1, 32);
    }
    EXPECT(!w->is_runtime_active() && !published, "an old publisher still works after shutdown()");
    EXPECT(core().initialize_from_file(g_config), "re-initialization failed");
    auto w2 = core().create_writer("selftest://lifecycle");
    auto r2 = core().create_reader("selftest://lifecycle");
    EXPECT(w2 && r2 && publish_seq(w2, 2, 32), "cannot publish after re-initialization");
    std::vector<uint8_t> buf(64);
    EXPECT(r2->poll(buf.data(), buf.size(), false) == 32, "cannot read after re-initialization");
    return true;
}

static bool t_timer() {
    std::atomic<int> ticks{0};
    auto timer = MB_DDF::Timer::SystemTimer::start("10ms", [&](void*) { ++ticks; });
    EXPECT(timer, "SystemTimer::start failed");
    tu::sleep_ms(500);
    timer->stop();
    EXPECT(ticks.load() >= 40 && ticks.load() <= 60, "%d ticks of a 10 ms timer in 500 ms (expected about 50)", ticks.load());
    note("%d ticks in 500 ms", ticks.load());
    return true;
}

static bool t_crc_match() {
    using dds::Crc32Implementation;
    const char check[] = "123456789";  // standard CRC-32 check value 0xCBF43926
    const uint32_t table = dds::crc32_reflected_with(Crc32Implementation::Table, check, 9);
    EXPECT(table == 0xCBF43926u, "table CRC-32 of \"123456789\" is %08x, expected cbf43926", table);
    EXPECT(dds::Message::verify_crc32_algorithms() == 0, "Message::verify_crc32_algorithms() failed");
    const char* env = std::getenv("MB_DDF_CRC32");
    const bool want_table = env != nullptr && std::string(env) == "table";
    if (!dds::crc32_hardware_available()) {
        EXPECT(dds::crc32_implementation() == Crc32Implementation::Table, "no CRC32 instructions, but the table is not used");
        note("this CPU has no CRC32 instructions; the table is used");
        return true;
    }
    const uint32_t hw = dds::crc32_reflected_with(Crc32Implementation::Hardware, check, 9);
    EXPECT(hw == 0xCBF43926u, "CRC-32 of \"123456789\" with the instructions is %08x, expected cbf43926", hw);
    std::vector<uint8_t> buf(65537 + 8);
    uint32_t x = 12345;
    for (auto& b : buf) b = uint8_t((x = x * 1103515245u + 12345u) >> 24);
    size_t cases = 0, wrong = 0;
    auto compare = [&](size_t off, size_t len) {
        ++cases;
        if (dds::crc32_reflected_with(Crc32Implementation::Hardware, buf.data() + off, len) !=
            dds::crc32_reflected_with(Crc32Implementation::Table, buf.data() + off, len)) ++wrong;
    };
    for (size_t off = 0; off < 8; ++off) {
        for (size_t len = 0; len <= 1100; ++len) compare(off, len);
        for (size_t len : {4095u, 4096u, 4097u, 16384u, 65536u, 65537u}) compare(off, len);
    }
    EXPECT(wrong == 0, "%zu of %zu lengths/alignments differ between the instructions and the table", wrong, cases);
    const auto impl = dds::crc32_implementation();
    EXPECT(impl == (want_table ? Crc32Implementation::Table : Crc32Implementation::Hardware),
           "the process uses the %s implementation, expected %s", dds::crc32_implementation_name(impl), want_table ? "table" : "hardware");
    note("%zu lengths 0..65537 at 8 alignments identical; this process uses the %s implementation", cases,
         dds::crc32_implementation_name(impl));
    return true;
}

static bool t_crc_interop() {
    using dds::Crc32Implementation;
    if (!dds::crc32_hardware_available()) {
        note("this CPU has no CRC32 instructions; nothing to compare");
        return true;
    }
    const auto saved = dds::crc32_implementation();
    auto w = core().create_writer("selftest://crc-mixed");
    auto r = core().create_reader("selftest://crc-mixed");
    EXPECT(w && r, "cannot create writer/reader");
    std::vector<uint8_t> buf(4096);
    bool ok = true;
    for (const auto writer_impl : {Crc32Implementation::Table, Crc32Implementation::Hardware}) {
        const auto reader_impl = writer_impl == Crc32Implementation::Table ? Crc32Implementation::Hardware : Crc32Implementation::Table;
        dds::set_crc32_implementation(writer_impl);
        for (uint32_t i = 0; i < 50; ++i) publish_seq(w, i, msg_size(i));
        dds::set_crc32_implementation(reader_impl);
        for (uint32_t i = 0; i < 50 && ok; ++i) {
            const size_t got = r->poll(buf.data(), buf.size(), false);
            tu::PayloadInfo info;
            ok = got == msg_size(i) && tu::check_payload(buf.data(), got, info) && info.seq == i;
            if (!ok)
                note("written with %s, read with %s: message %u not delivered intact (%zu bytes)",
                     dds::crc32_implementation_name(writer_impl), dds::crc32_implementation_name(reader_impl), i, got);
        }
    }
    dds::set_crc32_implementation(saved);
    EXPECT(ok, "the two implementations do not verify each other's messages");
    // Another process forced to the table (MB_DDF_CRC32=table) publishes; this process verifies with its default.
    auto r2 = core().create_reader("selftest://crc-xproc");
    EXPECT(r2, "cannot create reader");
    auto c = tu::spawn({"--config", g_config, "--role", "crc-pub", "selftest://crc-xproc", "300"}, {"MB_DDF_CRC32=table"});
    uint32_t got = 0, bad = 0;
    while (got < 300) {
        const int32_t n = r2->read_blocking(buf.data(), buf.size(), 5000000, false);
        if (n <= 0) break;
        tu::PayloadInfo info;
        if (!tu::check_payload(buf.data(), size_t(n), info) || info.seq != got) ++bad;
        ++got;
    }
    const int rc = tu::wait_exit(c, 10000);
    EXPECT(rc == 0 && c.text.find("IMPL=table") != std::string::npos, "table-mode publisher process: exit %d, output %s", rc, c.text.c_str());
    EXPECT(got == 300 && bad == 0 && r2->skipped_messages() == 0,
           "from the table-mode process: %u of 300 received, %u wrong, %llu skipped", got, bad, (unsigned long long)r2->skipped_messages());
    note("table <-> instructions in one process, and a table-mode process -> this process (%s): all verified",
         dds::crc32_implementation_name(saved));
    return true;
}

// ------------------------------------------------------------------ main
int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--config" && i + 1 < args.size()) g_config = args[++i];
        else if (args[i] == "--example" && i + 1 < args.size()) g_example = args[++i];
        else if (args[i] == "--verbose") g_verbose = true;
    }
    for (int i = 1; i + 1 < argc; ++i)
        if (std::string(argv[i]) == "--role") {
            // Helpers that open a topic another process registered first get a harmless
            // "Topic already registered" warning; only errors matter here.
            LOG_SET_LEVEL_ERROR();
            return role_main(argc - i + 1, argv + i - 1);
        }
    LOG_SET_LEVEL_WARN();

    const char* shm = std::getenv("MB_DDF_SHM_NAME");
    if (g_config.empty() || shm == nullptr || std::strncmp(shm, "/MB_DDF_SELFTEST", 16) != 0) {
        std::fprintf(stderr,
                     "usage: MB_DDF_SHM_NAME=/MB_DDF_SELFTEST_x mbddf_selftest --config FILE [--example FILE] [--verbose]\n"
                     "Use run_tests.sh, which creates a private segment and removes it afterwards.\n");
        return 2;
    }
    std::printf("MB_DDF functional test\n  library  %s\n  version  %.*s\n  checksum CRC-32 with the %s\n",
                tu::loaded_library().c_str(), int(MB_DDF::get_version().size()), MB_DDF::get_version().data(),
                dds::crc32_implementation() == dds::Crc32Implementation::Hardware ? "CRC32 instructions" : "lookup table");

    struct Test { const char* name; bool (*fn)(); };
    const Test tests[] = {
        {"configuration file parsing", t_config},
        {"initialize and version", t_init},
        {"in-order delivery, content check", t_order},
        {"read latest message", t_latest},
        {"short read buffer truncates", t_truncate},
        {"checksum on/off and mixed", t_checksum},
        {"blocking read: timeout and wake-up", t_blocking},
        {"zero-copy publish (begin/commit/fill)", t_zero_copy},
        {"callback subscriber", t_callback},
        {"observer and sequence numbers", t_observer},
        {"slow reader overtaken by writer", t_lapped},
        {"size and name rules, topic list", t_limits},
        {"publisher in another process", t_cross_process},
        {"fan-out to 3 subscriber processes", t_fan_out},
        {"recovery: lock holder dies", t_registry_recovery},
        {"recovery: publisher killed", t_killed_publisher},
        {"shutdown and re-initialize", t_lifecycle},
        {"SystemTimer 10 ms period", t_timer},
        {"CRC32 instructions match the table", t_crc_match},
        {"CRC32 implementations interoperate", t_crc_interop},
    };

    // Watchdog: a hung test (for example a lock that is never recovered) fails the run instead of blocking it.
    std::atomic<uint64_t> deadline{0};
    std::atomic<const char*> current{""};
    std::thread([&] {
        for (;;) {
            tu::sleep_ms(200);
            const uint64_t d = deadline.load();
            if (d != 0 && now_ns() > d) {
                std::printf("FAIL  %s: no result after 60 s, aborting\n", current.load());
                std::fflush(stdout);
                std::_Exit(3);
            }
        }
    }).detach();

    int passed = 0, failed = 0, index = 0;
    for (const Test& t : tests) {
        ++index;
        g_notes.clear();
        current = t.name;
        deadline = now_ns() + 60ULL * 1000000000ULL;
        const uint64_t t0 = now_ns();
        const bool ok = t.fn();
        deadline = 0;
        const double ms = double(now_ns() - t0) / 1e6;
        std::printf("[%02d] %s  %-40s %8.1f ms\n", index, ok ? "PASS" : "FAIL", t.name, ms);
        if (!ok || g_verbose)
            for (auto& n : g_notes) std::printf("       %s\n", n.c_str());
        std::fflush(stdout);
        (ok ? passed : failed)++;
    }
    core().shutdown();
    std::printf("RESULT functional: %d passed, %d failed\n", passed, failed);
    return failed == 0 ? 0 : 1;
}
