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
#include <new>
#include <thread>

#include <linux/futex.h>
#include <sys/ptrace.h>
#include <sys/stat.h>
#include <sys/syscall.h>

#ifndef MBDDF_EXPECTED_VERSION
#define MBDDF_EXPECTED_VERSION ""
#endif

namespace dds = MB_DDF::DDS;
using MB_DDF::Debug::LogLevel;
using MB_DDF::Debug::Logger;
using tu::now_ns;

// Counts the calling thread's C++ heap allocations, in this program and in libMB_DDF.so.
// Not inlined: GCC would warn about free() on memory from operator new.
static thread_local uint64_t t_allocations = 0;
__attribute__((noinline)) void* operator new(std::size_t size) {
    ++t_allocations;
    if (void* p = std::malloc(size != 0 ? size : 1)) return p;
    throw std::bad_alloc();
}
__attribute__((noinline)) void operator delete(void* p) noexcept { std::free(p); }
__attribute__((noinline)) void operator delete(void* p, std::size_t) noexcept { std::free(p); }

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
    if (role == "pub-traced") {  // publish one message under the parent's control, see kill_on_wake()
        auto w = core().create_writer(argv[3]);
        if (!w) return 4;
        if (ptrace(PTRACE_TRACEME, 0, nullptr, nullptr) != 0) return 5;
        raise(SIGSTOP);
        return publish_seq(w, 1, 64) ? 0 : 6;
    }
    if (role == "hold") {  // hold <topic> <cpu> <ms>: take the topic's write lock, use <ms> of CPU time, commit
        auto w = core().create_writer(argv[3]);
        if (!w) return 4;
        if (arg(4, -1) >= 0) tu::pin_thread(int(arg(4, -1)), 0);
        auto m = w->begin_message(64);
        if (!m.valid()) return 5;
        tu::fill_payload(static_cast<uint8_t*>(m.data()), 64, 1);
        std::printf("LOCKED\n");
        std::fflush(stdout);
        tu::use_cpu_ms(arg(5, 0));
        const uint64_t t_ns = now_ns();
        if (!m.commit(64)) return 6;
        std::printf("COMMIT=%llu\n", (unsigned long long)t_ns);
        return 0;
    }
    if (role == "wait") {  // wait <topic>: a callback subscriber that waits for messages until killed
        auto r = core().create_reader_after_current_sequence(argv[3], true, [](const void*, size_t, uint64_t) {});
        if (!r) return 4;
        tu::sleep_ms(50);  // its worker thread is waiting by now
        std::printf("READY\n");
        std::fflush(stdout);
        for (;;) tu::sleep_ms(1000);
    }
    return 2;
}

// Kills a "pub-traced" process at the worst moment: its message is visible, and it is about to make the
// system call that wakes the waiting subscribers. Returns false when it ended without such a call.
static bool kill_on_wake(tu::Child& c) {
    int status = 0;
    bool about_to_wake = false;
    while (waitpid(c.pid, &status, 0) == c.pid && WIFSTOPPED(status)) {
        if (WSTOPSIG(status) == SIGSTOP) {
            ptrace(PTRACE_SETOPTIONS, c.pid, nullptr, PTRACE_O_TRACESYSGOOD | PTRACE_O_EXITKILL);
        } else if (WSTOPSIG(status) == (SIGTRAP | 0x80)) {
            __ptrace_syscall_info info{};
            ptrace(PTRACE_GET_SYSCALL_INFO, c.pid, sizeof info, &info);
            about_to_wake = info.op == PTRACE_SYSCALL_INFO_ENTRY && info.entry.nr == SYS_futex && info.entry.args[1] == FUTEX_WAKE;
        }
        if (about_to_wake) {
            kill(c.pid, SIGKILL);
        } else {
            ptrace(PTRACE_SYSCALL, c.pid, nullptr, nullptr);
        }
    }
    close(c.out);
    return about_to_wake;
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

// A thread that waits for one message without a timeout. It shares ownership of everything it uses: when a test
// fails, the thread is still there after the test has returned.
struct BlockedReader {
    explicit BlockedReader(const char* topic) : reader(core().create_reader_after_current_sequence(topic)) {}
    static void start(const std::shared_ptr<BlockedReader>& self) {
        std::thread([self] {
            self->reader->read_blocking(self->buf.data(), self->buf.size(), 0, false);
            self->ended = true;
        }).detach();
        tu::sleep_ms(30);  // it is waiting by now
    }
    std::shared_ptr<dds::Subscriber> reader;
    std::vector<uint8_t> buf = std::vector<uint8_t>(256);
    std::atomic<bool> ended{false};
};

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

    // A reader that waits without a timeout and is unsubscribed by another thread ends with the next message.
    auto b = std::make_shared<BlockedReader>("selftest://block");
    EXPECT(b->reader, "cannot create the second reader");
    BlockedReader::start(b);
    b->reader->unsubscribe();
    for (uint32_t seq = 4; seq < 204 && !b->ended; ++seq) {
        publish_seq(w, seq, 48);
        tu::sleep_ms(5);
    }
    EXPECT(b->ended, "a blocked reader that another thread unsubscribed is still blocked after 200 more messages");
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

// poll(latest = false) returns 0 only when nothing newer is left. Messages of mixed length leave old ones behind at the
// end of the ring, and the oldest message is the next one that a busy writer overwrites.
static bool t_nothing_left() {
    const char* topic = "selftest://nothing-left";
    auto w = core().create_writer(topic);
    auto r = core().create_reader(topic);
    EXPECT(w && r, "cannot create writer/reader");
    uint8_t out[1100] = {}, in[1100];
    uint32_t seq = 0, x = 7;
    auto send = [&](std::shared_ptr<dds::Publisher>& p) {
        x = x * 1664525u + 1013904223u;
        ++seq;
        std::memcpy(out, &seq, sizeof seq);
        return p->publish(out, (x >> 8) % 100 == 0 ? 1040 : 16 + 8 * ((x >> 16) % 8));
    };
    auto drain = [&](std::shared_ptr<dds::Subscriber>& s, uint32_t& last) {
        while (s->poll(in, sizeof in, false) > 0) {
            uint32_t got = 0;
            std::memcpy(&got, in, sizeof got);
            if (got <= last) return false;
            last = got;
        }
        return true;
    };
    // 1. The writer pauses: an overrun reader and a new one both get everything that is left.
    uint32_t last = 0, early = 0, early_new = 0, wrong_count = 0;
    const uint32_t rounds = 300;
    for (uint32_t i = 0; i < rounds; ++i) {
        for (uint32_t k = 2500 + i % 7 * 300; k > 0; --k) EXPECT(send(w), "publish failed");
        EXPECT(drain(r, last), "messages out of order");
        early += last != seq;
        auto fresh = core().create_reader(topic);
        uint32_t last_new = 0;
        EXPECT(fresh && drain(fresh, last_new), "new reader: not created, or messages out of order");
        early_new += last_new != seq;
        wrong_count += fresh->skipped_messages() != 0;
        last = seq;
        while (r->poll(in, sizeof in, false) > 0) {}
    }
    EXPECT(early == 0 && early_new == 0 && wrong_count == 0,
           "0 although messages were left: overrun reader %u, new reader %u of %u; new readers that counted lost messages: %u",
           early, early_new, rounds, wrong_count);
    // 2. A damaged message is left out, but none of the good ones after it.
    auto dw = core().create_writer("selftest://damaged");
    auto dr = core().create_reader("selftest://damaged");
    EXPECT(dw && dr, "cannot create writer/reader");
    for (uint32_t i = 1; i <= 40; ++i) {
        auto m = dw->begin_message(sizeof i);
        EXPECT(m.valid(), "begin_message failed");
        void* const payload = m.data();
        std::memcpy(payload, &i, sizeof i);
        EXPECT(m.commit(sizeof i), "commit failed");
        if (i == 10) std::memset(payload, 0xFF, sizeof i);
    }
    uint32_t good = 0, unexpected = 0, expected = 1;
    {
        QuietLog quiet;  // the library reports the damaged message as an error
        while (dr->poll(in, sizeof in, false) > 0) {
            uint32_t n = 0;
            std::memcpy(&n, in, sizeof n);
            expected += expected == 10;
            unexpected += n != expected++;
            ++good;
        }
    }
    EXPECT(good == 39 && unexpected == 0, "one of 40 messages is damaged: %u read, %u of them not the expected one", good, unexpected);
#ifdef __SANITIZE_THREAD__
    // The reader copies without a lock and drops a copy that was overwritten meanwhile: a race by design, which the
    // thread sanitizer reports when both sides are in one process.
    note("writer that never pauses: left out in a build with the thread sanitizer");
    return true;
#endif
    // 3. The writer never pauses and the reader is slower: it still gets messages.
    std::atomic<bool> stop{false};
    std::atomic<uint32_t> sent{seq};
    std::thread writer([&] { while (!stop) { send(w); sent = seq; } });
    uint32_t got = 0, zero = 0, lost = 0;
    bool in_order = true;
    for (const uint64_t end = now_ns() + 700000000; now_ns() < end;) {
        const uint32_t before = sent;
        if (r->poll(in, sizeof in, false) == 0) {
            zero += before > last;
            continue;
        }
        uint32_t n = 0;
        std::memcpy(&n, in, sizeof n);
        in_order = in_order && n > last;
        lost += n > last + 1;
        last = n;
        ++got;
        for (const uint64_t until = now_ns() + 5000; now_ns() < until;) {}
    }
    stop = true;
    writer.join();
    EXPECT(in_order, "messages out of order");
    EXPECT(got > 100 && zero <= got / 1000, "writer that never pauses: %u messages read, but %u times 0 with messages left", got, zero);
    note("%u overruns with a pausing writer; with one that never pauses %u messages read, overrun %u times, false 0: %u", rounds, got, lost, zero);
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

    // A publisher that dies just before it wakes the waiting reader: the next message wakes the reader.
    auto b = std::make_shared<BlockedReader>("selftest://killed-waking");
    EXPECT(b->reader, "cannot create the waiting reader");
    BlockedReader::start(b);
    auto t = tu::spawn({"--config", g_config, "--role", "pub-traced", "selftest://killed-waking"});
    if (!kill_on_wake(t)) {
        note("not checked: a publisher killed just before its wake-up call (no ptrace)");
        return true;
    }
    auto next = core().create_writer("selftest://killed-waking");
    EXPECT(next, "cannot create the next writer");
    const bool slept = !b->ended;
    {
        QuietLog quiet;
        EXPECT(publish_seq(next, 2, 64), "publishing after a publisher died just before its wake-up call failed");
    }
    for (int i = 0; i < 200 && !b->ended; ++i) tu::sleep_ms(10);
    EXPECT(b->ended, "a publisher died just before its wake-up call; the next message does not wake the waiting reader");
    note("publisher killed just before its wake-up call%s; the next message woke the reader", slept ? "" : " (the reader was not asleep)");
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

// Standard output and standard error become a full pipe that nobody reads until read_all(): a terminal
// stopped with Ctrl+S, or an SSH session whose network is gone.
class StalledConsole {
public:
    StalledConsole() {
        std::fflush(stdout);
        int fds[2];
        if (pipe2(fds, O_CLOEXEC) != 0) return;
        saved_out_ = fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 3);
        saved_err_ = fcntl(STDERR_FILENO, F_DUPFD_CLOEXEC, 3);
        const std::string fill(4096, ' ');
        fcntl(fds[1], F_SETFL, O_NONBLOCK);
        while (write(fds[1], fill.data(), fill.size()) > 0) {
        }
        while (write(fds[1], fill.data(), 1) > 0) {
        }
        fcntl(fds[1], F_SETFL, 0);
        dup2(fds[1], STDOUT_FILENO);
        dup2(fds[1], STDERR_FILENO);
        close(fds[1]);
        read_end_ = fds[0];
    }
    ~StalledConsole() {
        if (read_end_ < 0) return;
        dup2(saved_out_, STDOUT_FILENO);
        dup2(saved_err_, STDERR_FILENO);
        close(saved_out_);
        close(saved_err_);
        close(read_end_);
    }
    bool ready() const { return read_end_ >= 0; }

    // The console works again: everything written to it, until it has been quiet for 300 ms.
    std::string read_all() {
        std::string text;
        pollfd pfd{read_end_, POLLIN, 0};
        while (poll(&pfd, 1, 300) > 0) {
            char buf[4096];
            const ssize_t n = read(read_end_, buf, sizeof buf);
            if (n <= 0) break;
            text.append(buf, size_t(n));
        }
        return text;
    }

private:
    int read_end_{-1}, saved_out_{-1}, saved_err_{-1};
};

static size_t count_of(const std::string& text, const std::string& what) {
    size_t n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + what.size())) ++n;
    return n;
}

static bool t_log_stalled() {
    auto w = core().create_writer("selftest://log");
    auto w2 = core().create_writer("selftest://log");
    EXPECT(w && w2, "cannot create writers");
    const std::vector<uint8_t> too_big(1u << 20);  // larger than the ring: publish() logs an error
    std::atomic<bool> realtime{false}, own_line{false}, library_line{false}, finished{false}, locked{false}, published{false};
    bool own_in_time = false, library_in_time = false, published_in_time = false;
    std::string text;
    {
        StalledConsole console;
        EXPECT(console.ready(), "cannot replace the console: %s", std::strerror(errno));
        std::vector<std::thread> threads;
        threads.emplace_back([] { LOG_WARN << "line from an ordinary thread"; });
        tu::sleep_ms(50);  // it is waiting for the console now, with the logger's lock held
        threads.emplace_back([&] {
            realtime = tu::pin_thread(-1, 80);
            if (realtime) {
                LOG_WARN << "line from a real-time thread";
                own_line = true;
                w->publish(too_big.data(), too_big.size());
                library_line = true;
            }
            finished = true;
        });
        threads.emplace_back([&] {
            auto m = w->begin_message(16);
            locked = true;
            LOG_WARN << "line from a thread that holds the write lock";
            m.cancel();
        });
        for (int i = 0; i < 3000 && !locked; ++i) tu::sleep_ms(1);
        threads.emplace_back([&] {
            const uint32_t x = 1;
            published = w2->publish(&x, sizeof x);
        });
        for (int i = 0; i < 3000 && !(finished && published); ++i) tu::sleep_ms(1);
        own_in_time = own_line;
        library_in_time = library_line;
        published_in_time = published;
        text = console.read_all();
        for (auto& t : threads) t.join();
        text += console.read_all();
    }
    EXPECT(published_in_time, "a publisher was blocked by another thread that waited for the console with the topic locked");
    EXPECT(count_of(text, "line from an ordinary thread") == 1 && count_of(text, "line from a thread that holds") == 1,
           "the lines of ordinary threads did not come out once each");
    if (!realtime) {
        note("no permission for real-time priorities: only the topic lock was checked");
        return true;
    }
    EXPECT(own_in_time, "a real-time thread was blocked by its log line while the console was stalled");
    EXPECT(library_in_time, "a real-time thread was blocked in publish() by the library's log line");
    EXPECT(count_of(text, "line from a real-time thread") == 1 && count_of(text, "message too large") == 1,
           "the lines of the real-time thread did not come out once each");
    note("real-time threads and holders of a topic lock went on while the console was stalled; all 4 lines came out later");
    return true;
}

static bool t_log_queue() {
    auto w = core().create_writer("selftest://log-queue");
    EXPECT(w, "cannot create writer");
    std::mutex mu;
    std::vector<std::string> lines;
    std::atomic<bool> gate{false};
    auto& logger = Logger::instance();
    logger.flush();
    logger.set_console_enabled(false);
    logger.add_callback([&](LogLevel, const std::string& line) {
        while (!gate) tu::sleep_ms(1);  // the output thread is stuck here while lines pile up
        std::lock_guard<std::mutex> lock(mu);
        lines.push_back(line);
    });
    // A thread that holds a topic's write lock uses the queue whatever its priority, so this needs no root.
    const int n = 600;  // the queue holds 512
    uint64_t allocations = 0;
    {
        auto m = w->begin_message(16);
        const uint64_t before = t_allocations;
        for (int i = 0; i < n; ++i) LOG_WARN << "queued line " << i << ' ' << 0.5 * i << " end";
        allocations = t_allocations - before;
        gate = true;
        m.cancel();
    }
    logger.flush();
    std::string chinese = "x";
    for (int i = 0; i < 200; ++i) chinese += "\xe5\xad\x97";
    LOG_WARN << chinese;
    {
        auto m = w->begin_message(16);
        LOG_WARN << chinese;
        m.cancel();
    }
    logger.flush();
    logger.clear_callbacks();
    logger.set_console_enabled(true);

    std::lock_guard<std::mutex> lock(mu);
    int received = 0, dropped = 0, last = -1;
    bool ordered = true;
    std::vector<std::string> texts;
    for (const auto& line : lines) {
        int i = 0;
        const size_t at = line.find("queued line "), report = line.find(" log lines dropped"), x = line.find(chinese.substr(0, 4));
        if (at != std::string::npos && std::sscanf(line.c_str() + at, "queued line %d", &i) == 1) {
            ordered = ordered && i > last && line.compare(line.size() - 4, 4, " end") == 0;
            last = i;
            ++received;
        } else if (report != std::string::npos) {
            dropped += std::atoi(line.c_str() + line.rfind(' ', report - 1) + 1);
        } else if (x != std::string::npos) {
            texts.push_back(line.substr(x));
        }
    }
    EXPECT(ordered, "queued lines came out damaged or in another order");
    EXPECT(received + dropped == n && dropped > 0, "%d lines written, %d came out and %d were reported dropped", n, received, dropped);
    EXPECT(allocations == 0, "%llu heap allocations for %d queued lines", (unsigned long long)allocations, n);
    EXPECT(texts.size() == 2 && texts[0] == chinese, "a long line from an ordinary thread was changed");
    EXPECT(texts[1] == chinese.substr(0, 1 + 78 * 3) + "...", "a long queued line was cut to %zu bytes: ...%s", texts[1].size(),
           texts[1].substr(texts[1].size() > 12 ? texts[1].size() - 12 : 0).c_str());
    note("%d of %d lines came out in order, %d reported dropped, no heap allocation", received, n, dropped);
    return true;
}

static bool t_log_callback() {
    // The library logs inside publish() at DEBUG level. A callback that publishes every line, those included,
    // must not keep itself going, neither in an ordinary thread nor in the output thread.
    auto events = core().create_writer("selftest://log-events");
    auto data = core().create_writer("selftest://log-data");
    EXPECT(events && data, "cannot create writers");
    auto& logger = Logger::instance();
    std::atomic<int> calls{0};
    logger.flush();
    logger.set_console_enabled(false);
    logger.add_callback([&](LogLevel, const std::string& line) {
        static thread_local bool busy = false;
        ++calls;
        if (busy) return;
        busy = true;
        events->publish(line.data(), line.size());
        busy = false;
    });
    LOG_SET_LEVEL_DEBUG();
    for (uint32_t i = 0; i < 20; ++i) {
        data->publish(&i, sizeof i);  // two DEBUG lines, which this thread writes after publish() has released the lock
        auto m = data->begin_message(16);
        LOG_WARN << "line";
        tu::sleep_ms(2);  // still holding the lock: the output thread takes the line and calls the callback
        m.cancel();
    }
    logger.flush();
    const int early = calls;
    tu::sleep_ms(200);
    const int late = calls;
    LOG_SET_LEVEL_WARN();
    logger.flush();
    logger.clear_callbacks();
    logger.set_console_enabled(true);
    EXPECT(early == late, "a callback that publishes keeps producing log lines: %d calls, 200 ms later %d", early, late);
    EXPECT(early >= 60, "only %d calls for 60 lines", early);
    note("20 log lines and 20 messages at DEBUG level caused %d callbacks, then none", early);
    return true;
}

static bool t_killed_waiter() {
    const char* topic = "selftest://killed-waiter";
    for (int i = 0; i < 3; ++i) {
        auto c = tu::spawn({"--config", g_config, "--role", "wait", topic});
        EXPECT(tu::wait_for(c, "READY", 15000), "subscriber process did not start: %s", c.text.c_str());
        kill(c.pid, SIGKILL);
        tu::wait_exit(c, 5000);
    }
    std::atomic<uint32_t> got{0};
    auto s = core().create_reader_after_current_sequence(topic, true, [&](const void*, size_t, uint64_t) { ++got; });
    EXPECT(s, "cannot create subscriber");
    tu::sleep_ms(20);  // it is waiting now
    auto c = tu::spawn({"--config", g_config, "--role", "pub", topic, "200", "64"});
    const int rc = tu::wait_exit(c, 10000);
    for (int i = 0; i < 500 && got < 200; ++i) tu::sleep_ms(10);
    s.reset();
    EXPECT(rc == 0, "publish() did not return after waiting subscribers had been killed (publisher process: %d)", rc);
    EXPECT(got == 200, "the subscriber received %u of 200 messages", got.load());
    note("3 waiting subscribers killed; a new publisher and a new subscriber exchanged 200 messages");
    return true;
}

// A thread that publishes one message, at a real-time priority when `prio` > 0. Shared like BlockedReader.
struct BlockedPublisher {
    explicit BlockedPublisher(const char* topic) : writer(core().create_writer(topic)) {}
    static void start(const std::shared_ptr<BlockedPublisher>& self, uint32_t seq, int cpu, int prio) {
        std::thread([self, seq, cpu, prio] {
            self->ready = tu::pin_thread(cpu, prio);
            uint8_t b[64];
            tu::fill_payload(b, sizeof b, seq);
            self->begin = now_ns();
            self->ok = self->writer->publish(b, sizeof b);
            self->end = now_ns();
        }).detach();
    }
    double ms() const { return double(end - begin) / 1e6; }
    std::shared_ptr<dds::Publisher> writer;
    std::atomic<bool> ready{false}, ok{false};
    std::atomic<uint64_t> begin{0}, end{0};
};

static bool t_priority_inheritance() {
    const char* topic = "selftest://inherit";
    auto r = core().create_reader(topic);
    EXPECT(r, "cannot create reader");
    std::vector<uint8_t> buf(256);
    tu::PayloadInfo info;
    // 1. The process that holds the write lock is killed while a publisher waits for the lock.
    for (uint32_t seq = 10; seq < 15; ++seq) {
        auto p = std::make_shared<BlockedPublisher>(topic);  // before the lock is taken: this needs it, too
        EXPECT(p->writer, "cannot create writer");
        auto c = tu::spawn({"--config", g_config, "--role", "hold", topic, "-1", "60000"});
        EXPECT(tu::wait_for(c, "LOCKED", 15000), "process that holds the lock did not start: %s", c.text.c_str());
        BlockedPublisher::start(p, seq, -1, 0);
        tu::sleep_ms(30);
        const bool waited = p->begin != 0 && p->end == 0;
        kill(c.pid, SIGKILL);
        tu::wait_exit(c, 5000);
        for (int i = 0; i < 3000 && p->end == 0; ++i) tu::sleep_ms(1);
        EXPECT(waited, "publish() did not wait for the process that holds the write lock");
        EXPECT(p->end != 0 && p->ok, "publish() %s after the process that held the write lock was killed",
               p->end == 0 ? "never returned" : "failed");
        const size_t got = r->poll(buf.data(), buf.size(), false);
        EXPECT(got == 64 && tu::check_payload(buf.data(), got, info) && info.seq == seq,
               "after the takeover: %zu bytes, seq %u (expected seq %u)", got, info.seq, seq);
    }
    // 2. On one CPU: an ordinary process holds the write lock and needs 50 ms of CPU time before it lets go, a real-time
    // thread wants to publish, and a real-time thread with a priority between them computes for 600 ms. Only priority
    // inheritance lets the holder run before the computation is over.
    cpu_set_t set;
    CPU_ZERO(&set);
    sched_getaffinity(0, sizeof set, &set);
    int cpu = CPU_SETSIZE - 1;
    while (cpu > 0 && !CPU_ISSET(cpu, &set)) --cpu;
    double publish_ms = 0;
    bool conclusive = false;
    for (int attempt = 0; attempt < 5 && !conclusive; ++attempt) {
        auto p = std::make_shared<BlockedPublisher>(topic);
        EXPECT(p->writer, "cannot create writer");
        auto c = tu::spawn({"--config", g_config, "--role", "hold", topic, std::to_string(cpu), "50"});
        EXPECT(tu::wait_for(c, "LOCKED", 15000), "process that holds the lock did not start: %s", c.text.c_str());
        bool realtime = false;
        std::thread middle([&] {
            realtime = tu::pin_thread(cpu, 20);
            if (!realtime) return;
            BlockedPublisher::start(p, 100 + uint32_t(attempt), cpu, 20);  // inherits this thread's priority and CPU,
            tu::pin_thread(-1, 10);                                        // so it runs now, before the computation
            const uint64_t end = now_ns() + 600000000ULL;
            while (now_ns() < end) {
            }
        });
        middle.join();
        const int rc = tu::wait_exit(c, 15000);
        if (!realtime) {
            note("publish() takes the write lock over when its holder is killed; no permission for real-time priorities: "
                 "priority inheritance was not checked");
            return true;
        }
        for (int i = 0; i < 5000 && p->end == 0; ++i) tu::sleep_ms(1);
        const size_t at = c.text.find("COMMIT=");
        EXPECT(rc == 0 && at != std::string::npos, "process that holds the lock: exit %d, output %s", rc, c.text.c_str());
        EXPECT(p->ready && p->ok && p->end != 0, "the real-time thread could not publish");
        conclusive = p->begin < std::strtoull(c.text.c_str() + at + 7, nullptr, 10);  // it came while the lock was held
        publish_ms = p->ms();
    }
    EXPECT(conclusive, "the real-time thread never met the held lock in 5 attempts");
    EXPECT(publish_ms < 300, "a real-time publish() waited %.0f ms: the ordinary process that holds the write lock got no CPU time "
           "while a thread of a lower real-time priority computed for 600 ms (no priority inheritance)", publish_ms);
    note("publish() takes the write lock over when its holder is killed; real-time publish() waited %.0f ms for a holder that "
         "needed 50 ms, while a thread of a priority between them wanted the CPU for 600 ms", publish_ms);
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
        {"logging while the console is stalled", t_log_stalled},
        {"log queue: order, overflow, long lines", t_log_queue},
        {"log callback that publishes messages", t_log_callback},
        {"recovery: waiting subscriber killed", t_killed_waiter},
        {"write lock: takeover, priority inheritance", t_priority_inheritance},
        {"poll() returns 0 only when nothing is left", t_nothing_left},
    };

    // Watchdog: a hung test (for example a lock that is never recovered) fails the run instead of blocking it.
    static std::atomic<uint64_t> deadline{0};  // static: the thread outlives main()
    static std::atomic<const char*> current{""};
    std::thread([] {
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
