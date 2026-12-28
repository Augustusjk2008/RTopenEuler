// Self-test of mbddf_topic.h against the real MB_DDF library. Run through run_tests.sh (PC) or by hand on the board:
//   MB_DDF_SHM_NAME=/MB_DDF_SELFTEST_x topic_selftest CONFIG
// CONFIG is a dds.ini with a small ring (64 KiB), so that readers can be made to fall behind quickly.
//
// The two halves of the two-process test are separate runs of this program, started by the run script:
//   topic_selftest CONFIG stress-reader TOPIC SECONDS        topic_selftest CONFIG stress-writer TOPIC SECONDS
// The failover test is one reader and two writers, main (source 5) and standby (source 6); the run script kills the main:
//   topic_selftest CONFIG failover-reader TOPIC SECONDS      topic_selftest CONFIG paced-writer TOPIC SECONDS SOURCE
// One more run uses a config with the smallest ring (9 KiB), which cannot hold a whole 4 KiB image:
//   topic_selftest SMALL_CONFIG small-ring
//
// This program never starts another process, and never more than one extra thread at a time (three short-lived
// ones in all, for the wait() checks): a mistake in a test must not be able to multiply processes or threads.
#include "device_state.h"
#include "mbddf_topic.h"
#include "wire_check.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace std::chrono_literals;
using bus::detail::Taken;

namespace {

int g_checks = 0;
int g_unexpected = 0;

void check(bool ok, const char* what) {
    ++g_checks;
    std::printf("    %s %s\n", ok ? "[ok]        " : "[UNEXPECTED]", what);
    std::fflush(stdout);
    if (!ok) ++g_unexpected;
}

MB_DDF::DDS::DDSCore& core() { return MB_DDF::DDS::DDSCore::instance(); }

template <typename T>
bool same(const T& a, const T& b) { return std::memcmp(&a, &b, sizeof(T)) == 0; }

std::string hex(const uint8_t* data, size_t size) {
    std::string out;
    char text[4];
    for (size_t i = 0; i < size; ++i) {
        std::snprintf(text, sizeof text, "%02X", data[i]);
        if (i != 0) out += (i % 16 == 0) ? "\n" : " ";
        out += text;
    }
    return out;
}

// ---- image types used by the tests ---------------------------------------------------------------------------
struct Demo32 { uint64_t w[4]; };
template <size_t N> struct Blob { uint8_t bytes[N]; };
struct WithDefaults {          // default values, and 7 + 6 bytes of padding that the compiler adds
    uint8_t mode = 7;
    double gain = 1.5;
    uint16_t tag = 0x1234;
};
static_assert(sizeof(WithDefaults) == 24, "WithDefaults");
struct Checked {               // 1 KiB; sum = the sum of all words, so that a torn copy is recognised
    bus::ImageHead head;
    uint64_t word[126];
    uint64_t sum;
};
static_assert(sizeof(Checked) == 1024, "Checked");
struct DeviceStateV2 {         // DeviceState with one field appended
    DeviceState v1;
    double extra;
};
struct DeviceStateSchema2 {    // the same bytes under another layout version
    static constexpr uint8_t SCHEMA = 2;
    DeviceState s;
};

// The library's encoder and decoder without MB_DDF, the way StateWriter and StateReader use them.
template <typename Image>
struct Enc {
    Image image{};
    uint8_t sent[sizeof(Image)] = {};
    uint8_t out[sizeof(bus::Header) + sizeof(Image)];
    bus::detail::WriterState state;
    uint8_t source = 1, schema = 1;
    const uint8_t* bytes() const { return reinterpret_cast<const uint8_t*>(&image); }
    size_t full() { return bus::detail::encode_full(bytes(), sent, sizeof(Image), source, schema, state, out); }
    /// 0 = nothing changed; a whole image when the partial message would not be shorter.
    size_t update() {
        if (state.full_requested) return full();
        const size_t n = bus::detail::encode_partial(bytes(), sent, sizeof(Image), source, schema, state, out);
        return n == bus::detail::NOT_SHORTER ? full() : n;
    }
};
template <typename Image>
struct Dec {
    Image image{};
    bus::detail::ReaderState state;
    uint8_t schema = 1;
    Taken feed(const void* data, size_t size) {
        return bus::detail::decode_state(static_cast<const uint8_t*>(data), size, schema, reinterpret_cast<uint8_t*>(&image),
                                         sizeof(Image), state);
    }
    bool taken(const void* data, size_t size) { const Taken t = feed(data, size); return t == Taken::Full || t == Taken::Partial; }
    bool valid() const { return state.valid; }
};

void fill(DeviceState& s, uint32_t i) {
    s.head.status = bus::IMAGE_OK;
    s.fast.value[0] = 0.001 * i;
    s.fast.value[1] = 0.5 + 0.002 * i;
    s.fast.value[2] = 1.0 + 0.003 * i;
}

std::vector<uint8_t> raw_event(uint8_t flags, uint8_t source, uint32_t seq, uint16_t number, uint16_t level,
                               const void* body, size_t size, uint8_t kind = bus::KIND_EVENT, uint8_t version = bus::VERSION) {
    const bus::Header h{bus::MAGIC, version, kind, flags, source, 0, 1, seq, number, level};
    std::vector<uint8_t> out(sizeof h + size);
    std::memcpy(out.data(), &h, sizeof h);
    if (size != 0) std::memcpy(out.data() + sizeof h, body, size);
    return out;
}

// =============================================================================================================
// G: encoder and decoder alone
// =============================================================================================================
void g1_bytes() {
    std::puts("\nG1  the bytes of the three kinds of state message (document 2.1 and 3.2)");
    Enc<Demo32> enc;
    enc.source = 5;
    enc.image = Demo32{{0x1111111111111111ull, 0x2222222222222222ull, 0x3333333333333333ull, 0x4444444444444444ull}};
    const size_t full = enc.update();
    const std::string full_bytes = hex(enc.out, full);
    enc.image.w[0] = 0xAAAAAAAAAAAAAAAAull;
    enc.image.w[2] = 0xCCCCCCCCCCCCCCCCull;
    const size_t partial = enc.update();
    const std::string partial_bytes = hex(enc.out, partial);
    const size_t nothing = enc.update();
    check(full == 48 && partial == 40 && nothing == 0 &&
              full_bytes == "4D 42 01 01 01 05 00 01 00 00 00 00 20 00 00 00\n11 11 11 11 11 11 11 11 22 22 22 22 22 22 22 22\n"
                            "33 33 33 33 33 33 33 33 44 44 44 44 44 44 44 44" &&
              partial_bytes == "4D 42 01 01 00 05 00 01 01 00 00 00 20 00 02 00\n00 00 08 00 AA AA AA AA AA AA AA AA 10 00 08 00\n"
                               "CC CC CC CC CC CC CC CC",
          "whole image = header + image; partial = header + {offset, len, bytes} per changed 8-byte group; no change = nothing to send");

    // When the partial message would not be shorter, a whole image is sent instead (W5): three of four groups changed.
    enc.image.w[0] = 1; enc.image.w[1] = 2; enc.image.w[3] = 4;
    const size_t n = enc.update();
    bus::Header h;
    std::memcpy(&h, enc.out, sizeof h);
    check(n == 48 && h.flags == bus::FLAG_FULL && h.seq == 2 && h.b == 0, "a partial message that would not be shorter becomes a whole image");

    // Images of any length, also not a multiple of 8, and the smallest one.
    bool ok = true;
    for (size_t total : {size_t{1}, size_t{7}, size_t{8}, size_t{9}, size_t{12}, size_t{31}, size_t{4095}, size_t{4096}}) {
        std::vector<uint8_t> image(total, 0), sent(total, 0), out(16 + total), copy(total, 0xEE);
        bus::detail::WriterState ws;
        bus::detail::ReaderState rs;
        std::mt19937 random(static_cast<uint32_t>(total));
        for (int round = 0; round < 300; ++round) {
            if (round != 0) {
                if (round % 3 == 0) image[total - 1] ^= 0x5A;                          // the last byte
                if (round % 5 == 0) image[random() % total] = static_cast<uint8_t>(random());
                if (round % 7 == 0) for (auto& b : image) b = static_cast<uint8_t>(random());
            }
            size_t size = ws.full_requested ? bus::detail::NOT_SHORTER
                                            : bus::detail::encode_partial(image.data(), sent.data(), total, 1, 1, ws, out.data());
            if (size == bus::detail::NOT_SHORTER) size = bus::detail::encode_full(image.data(), sent.data(), total, 1, 1, ws, out.data());
            if (size == 0) continue;
            ok = ok && check::writer_rule_broken(out.data(), size, total) == nullptr && size <= 16 + total;
            const Taken t = bus::detail::decode_state(out.data(), size, 1, copy.data(), total, rs);
            ok = ok && (t == Taken::Full || t == Taken::Partial) && rs.valid && copy == image;
        }
    }
    check(ok, "images of 1, 7, 8, 9, 12, 31, 4095 and 4096 bytes: every message obeys the rules of 3.2 and gives the right copy");
}

// The encoder against the independent reader, the independent writer against the decoder, with messages lost at
// random: a copy that says valid is never different from the writer's image, and both readers always agree.
void g2_property() {
    std::puts("\nG2  library and independent implementation against each other, 200,000 messages with random loss");
    std::mt19937 random(11);
    unsigned long long wrong = 0, disagree = 0, valid_count = 0, broken_rules = 0, delivered = 0;
    {   // library writer -> library reader + independent reader
        Enc<Checked> enc;
        Dec<Checked> dec;
        check::Reader other(1, sizeof(Checked));
        for (int i = 0; i < 100000; ++i) {
            const unsigned what = random() % 16;
            for (unsigned k = 0; k < what % 5; ++k) enc.image.word[random() % 126] = (uint64_t{random()} << 32) | random();
            if (what == 9) for (auto& w : enc.image.word) w = random();
            if (what == 12) reinterpret_cast<uint8_t*>(&enc.image)[random() % sizeof(Checked)] ^= 0x01;
            if (i % 50 == 49) enc.state.full_requested = true;
            const size_t size = enc.update();
            if (size == 0) continue;
            if (check::writer_rule_broken(enc.out, size, sizeof(Checked)) != nullptr) ++broken_rules;
            if (random() % 10 == 0) continue;                                  // this message is lost
            ++delivered;
            dec.feed(enc.out, size);
            other.on_message(enc.out, size);
            if (dec.valid() != other.valid()) ++disagree;
            if (dec.valid()) { ++valid_count; if (!same(dec.image, enc.image)) ++wrong; }
            if (other.valid() && std::memcmp(other.image.data(), &enc.image, sizeof(Checked)) != 0) ++wrong;
        }
    }
    {   // independent writer (any ranges, also not on 8-byte boundaries, also "no change") -> both readers
        check::Writer writer(1, 1, sizeof(Checked));
        Dec<Checked> dec;
        check::Reader other(1, sizeof(Checked));
        for (int i = 0; i < 100000; ++i) {
            std::vector<bus::Range> ranges;
            size_t from = random() % 64;
            for (unsigned k = random() % 4; k > 0 && from < sizeof(Checked); --k) {
                const size_t len = 1 + random() % 40;
                if (from + len > sizeof(Checked)) break;
                for (size_t b = 0; b < len; ++b) writer.image[from + b] = static_cast<uint8_t>(random());
                ranges.push_back(bus::Range{static_cast<uint16_t>(from), static_cast<uint16_t>(len)});
                from += len + 1 + random() % 300;
            }
            const std::vector<uint8_t> message = (i % 40 == 0) ? writer.full() : writer.partial(ranges);
            if (random() % 10 == 0) continue;
            ++delivered;
            dec.feed(message.data(), message.size());
            other.on_message(message.data(), message.size());
            if (dec.valid() != other.valid()) ++disagree;
            if (dec.valid()) { ++valid_count; if (std::memcmp(&dec.image, writer.image.data(), sizeof(Checked)) != 0) ++wrong; }
        }
    }
    std::printf("    delivered %llu, copy valid after %llu of them; valid but wrong: %llu; readers disagree: %llu; messages of the "
                "library that break a rule of 3.2: %llu\n", delivered, valid_count, wrong, disagree, broken_rules);
    check(wrong == 0 && disagree == 0 && broken_rules == 0 && valid_count > 10000 && valid_count < delivered,
          "never valid but wrong; the two readers agree on every message");
}

void g3_reader_rules() {
    std::puts("\nG3  the reader's rules one by one (document 2.4, 3.2, 3.4)");
    const auto start = [](check::Writer& w, Dec<DeviceState>& d) {
        for (size_t i = 0; i < w.image.size(); ++i) w.image[i] = static_cast<uint8_t>(i * 7 + 1);
        const auto m = w.full();
        return d.taken(m.data(), m.size());
    };
    const std::vector<bus::Range> two = {bus::Range{8, 24}, bus::Range{32, 16}};
    {
        check::Writer w(1, 1, 80);
        Dec<DeviceState> d;
        bool ok = start(w, d);
        w.image[10] ^= 0xFF; w.image[40] ^= 0xFF;
        auto m = w.partial(two);
        const DeviceState before = d.image;
        ok = ok && d.feed(m.data(), m.size() - 6) == Taken::Rejected && !d.valid() && same(d.image, before);
        check(ok, "a cut-off message: nothing of it is applied and the copy is invalid at once");
    }
    {
        check::Writer a(1, 1, 80), b(2, 1, 80);
        Dec<DeviceState> d;
        bool ok = start(a, d);
        b.full();                                                  // b: seq 0, never sent
        b.image[12] = 0x99;
        const auto m = b.partial({bus::Range{8, 8}});              // b: seq 1 = what the reader expects from a
        ok = ok && d.feed(m.data(), m.size()) == Taken::Gap && !d.valid();
        check(ok, "a partial update from another writer that carries the expected counter value is not applied");
    }
    {
        check::Writer w(1, 1, 80);
        Dec<DeviceState> d;
        bool ok = start(w, d);
        auto m = w.partial({});
        ok = ok && m.size() == 16 && d.feed(m.data(), m.size()) == Taken::Partial && d.valid();
        w.partial({});                                             // one "no change" is lost
        m = w.partial({bus::Range{8, 8}});
        ok = ok && d.feed(m.data(), m.size()) == Taken::Gap && !d.valid();
        m = w.partial({bus::Range{8, 8}});
        ok = ok && d.feed(m.data(), m.size()) == Taken::WithoutFull && !d.valid();
        m = w.full();
        ok = ok && d.feed(m.data(), m.size()) == Taken::Full && d.valid();
        check(ok, "\"no change\" keeps the copy valid; a lost one is noticed; then only a whole image makes the copy valid again");
    }
    {
        bool ok = true;
        const auto rejected = [&](const std::vector<uint8_t>& m) {
            check::Writer w(1, 1, 80);
            Dec<DeviceState> d;
            const bool started = start(w, d);
            const DeviceState before = d.image;
            return started && d.feed(m.data(), m.size()) == Taken::Rejected && !d.valid() && same(d.image, before);
        };
        check::Writer w(1, 1, 80);
        w.full();                                                  // the hand-made messages below carry seq 1
        const auto good = w.partial(two);
        std::vector<uint8_t> past_end(16 + 4 + 16, 0x77);            // one complete range whose only fault is 72 + 16 > 80
        { const bus::Header h{bus::MAGIC, bus::VERSION, bus::KIND_STATE, 0, 1, 0, 1, 1, 80, 1};
          const bus::Range r{72, 16};
          std::memcpy(past_end.data(), &h, 16); std::memcpy(past_end.data() + 16, &r, 4); }
        auto empty_range = good;   { const bus::Range r{8, 0}; std::memcpy(empty_range.data() + 16, &r, 4); }
        auto count1 = good; count1[14] = 1;
        auto count3 = good; count3[14] = 3;
        auto count0 = good; count0[14] = 0;
        auto trailing = good; trailing.push_back(0); trailing.push_back(0);
        std::vector<uint8_t> longer(16 + 4 + 76 + 4 + 4, 0);       // two correct ranges, but longer than a whole image
        { const bus::Header h{bus::MAGIC, bus::VERSION, bus::KIND_STATE, 0, 1, 0, 1, 1, 80, 2};
          const bus::Range r1{0, 76}, r2{76, 4};
          std::memcpy(longer.data(), &h, 16); std::memcpy(longer.data() + 16, &r1, 4); std::memcpy(longer.data() + 96, &r2, 4); }
        {   // the unchanged message is taken: what follows is rejected because of the change made to it
            check::Writer w0(1, 1, 80);
            Dec<DeviceState> d0;
            ok = ok && start(w0, d0) && d0.feed(good.data(), good.size()) == Taken::Partial;
        }
        ok = ok && rejected(past_end) && rejected(empty_range) && rejected(count1) && rejected(count3) && rejected(count0) &&
             rejected(trailing) && rejected(longer) && rejected(std::vector<uint8_t>(good.begin(), good.begin() + 15)) &&
             rejected(std::vector<uint8_t>());
        check(ok, "range past the end, empty range, wrong range count (1, 3, 0 for 2), bytes after the last range, longer than a "
                  "whole image, 15 bytes, 0 bytes: rejected");
        const auto with = [&](size_t offset, uint8_t value) { auto m = good; m[offset] = value; return m; };
        ok = rejected(with(0, 0)) && rejected(with(2, 2)) && rejected(with(3, bus::KIND_EVENT)) && rejected(with(4, 0x80)) &&
             rejected(with(4, bus::FLAG_TEXT)) && rejected(with(7, 2)) && rejected(with(12, 72)) && rejected(with(13, 0x20));
        auto full = w.full();
        auto full_count = full; full_count[14] = 1;
        ok = ok && rejected(full_count) && rejected(std::vector<uint8_t>(full.begin(), full.end() - 8));
        // The reserved byte is not checked (2.2).
        check::Writer w2(1, 1, 80);
        Dec<DeviceState> d2;
        ok = ok && start(w2, d2);
        auto reserved = w2.partial({bus::Range{8, 8}});
        reserved[6] = 0xFF;
        ok = ok && d2.feed(reserved.data(), reserved.size()) == Taken::Partial;
        check(ok, "other magic, version, kind, flags, schema or image size, a whole image with a range count or cut short: rejected; "
                  "the reserved byte is not looked at");
    }
    {
        check::Writer w(1, 1, 80);
        Dec<DeviceState> d;
        bool ok = start(w, d);
        for (uint32_t i = 0; i < 70000 && ok; ++i) {
            w.image[8 + i % 24] = static_cast<uint8_t>(i);
            const auto m = w.partial({bus::Range{8, 24}});
            ok = d.feed(m.data(), m.size()) == Taken::Partial;
        }
        ok = ok && std::memcmp(&d.image, w.image.data(), 80) == 0;
        // The counter passes its largest value.
        check::Writer w2(1, 1, 80);
        Dec<DeviceState> d2;
        w2.seq = 0xFFFFFFF0u;
        ok = ok && start(w2, d2);
        for (int i = 0; i < 40 && ok; ++i) {
            w2.image[9] = static_cast<uint8_t>(i);
            const auto m = w2.partial({bus::Range{8, 8}});
            ok = d2.feed(m.data(), m.size()) == Taken::Partial;
        }
        ok = ok && w2.seq == 25;
        w2.partial({});
        const auto m = w2.partial({bus::Range{8, 8}});
        ok = ok && d2.feed(m.data(), m.size()) == Taken::Gap;
        check(ok, "70,000 partial updates in a row are taken; the counter passes 0xFFFFFFFF without a false gap, and a real gap "
                  "after it is still seen");
    }
}

void g4_growth() {
    std::puts("\nG4  an image that grew at its end (80 -> 88 bytes, same schema; document 3.7)");
    check::Writer w(1, 1, 88);
    Dec<DeviceState> old_reader;
    Dec<DeviceStateV2> new_reader;
    for (size_t i = 0; i < 88; ++i) w.image[i] = static_cast<uint8_t>(i + 1);
    auto m = w.full();
    bool ok = old_reader.taken(m.data(), m.size()) && new_reader.taken(m.data(), m.size()) &&
              std::memcmp(&old_reader.image, w.image.data(), 80) == 0 && std::memcmp(&new_reader.image, w.image.data(), 88) == 0;
    for (int i = 0; i < 4 && ok; ++i) {
        for (size_t b = 64; b < 88; ++b) w.image[b] = static_cast<uint8_t>(w.image[b] + 3);
        m = w.partial({bus::Range{64, 24}, bus::Range{80, 8}});     // across the old end, and completely behind it
        ok = old_reader.feed(m.data(), m.size()) == Taken::Partial && new_reader.feed(m.data(), m.size()) == Taken::Partial &&
             std::memcmp(&old_reader.image, w.image.data(), 80) == 0 && std::memcmp(&new_reader.image, w.image.data(), 88) == 0;
    }
    check(ok, "the old reader uses the 80 bytes it knows (ranges are cut at its end or skipped) and keeps working");
    check::Writer old_writer(1, 1, 80);
    Dec<DeviceStateV2> needs_more;
    Dec<DeviceStateSchema2> other_schema;
    other_schema.schema = 2;
    m = old_writer.full();
    check(needs_more.feed(m.data(), m.size()) == Taken::Rejected && other_schema.feed(m.data(), m.size()) == Taken::Rejected,
          "a reader that needs 88 bytes rejects an 80-byte image; a reader of another schema rejects it too");
}

void g5_garbage() {
    std::puts("\nG5  200,000 damaged and random messages (meaningful under -fsanitize=address,undefined)");
    std::mt19937 random(7);
    Enc<DeviceState> enc;
    Dec<DeviceState> dec;
    unsigned long long taken = 0, not_taken = 0;
    for (int i = 0; i < 200000; ++i) {
        std::vector<uint8_t> message;
        if (i % 4 == 0) {
            message.resize(random() % 300);
            for (auto& b : message) b = static_cast<uint8_t>(random());
            if (message.size() >= 4 && i % 8 == 0) { message[0] = 0x4D; message[1] = 0x42; message[2] = 1; message[3] = 1; }
        } else {
            enc.image.fast.value[random() % 3] += 1.0;
            if (random() % 3 == 0) enc.image.slow.counter++;
            if (random() % 50 == 0) enc.state.full_requested = true;
            const size_t n = enc.update();
            message.assign(enc.out, enc.out + n);
            for (unsigned k = random() % 3; k > 0 && n != 0; --k) message[random() % 24 % n] = static_cast<uint8_t>(random());
            if (random() % 5 == 0) message.resize(random() % (n + 1));
        }
        std::vector<uint8_t> exact(message);                          // exactly sized: a read past the end is seen
        (dec.taken(exact.data(), exact.size()) ? taken : not_taken)++;
    }
    std::printf("    taken %llu, not taken %llu\n", taken, not_taken);
    check(taken > 1000 && not_taken > 100000, "no crash, no access outside the message or the copy");
}

// =============================================================================================================
// L: the classes over MB_DDF
// =============================================================================================================
void l1_roundtrip() {
    std::puts("\nL1  StateWriter and StateReader over MB_DDF: 1,000 updates; every message checked by the independent reader");
    const std::string topic = "local://selftest/l1";
    auto raw = core().create_subscriber(topic);                       // sees the bytes the library publishes
    bus::WriterOptions options;
    options.full_every_ms = 0;                                        // by count only: the numbers below are exact
    bus::StateWriter<DeviceState> writer(topic, 5, options);
    bus::StateReader<DeviceState> reader(topic);
    check::Reader other(1, sizeof(DeviceState));
    uint8_t in[bus::MAX_MESSAGE];
    bool equal = true, rules = true, first_full = false, counted = true;
    uint32_t expect_seq = 0;
    size_t partial_bytes = 0, partial_count = 0;
    for (uint32_t i = 1; i <= 1000; ++i) {
        fill(writer.image(), i);
        if (i % 50 == 0) { writer->slow.mode = static_cast<uint8_t>(1 + i % 3); writer->slow.fault_bits = i; }
        if (i == 500) writer->config.limit[2] = 9.5f;
        equal = writer.publish() && equal;
        const DeviceState* copy = reader.read();
        equal = equal && copy != nullptr && same(*copy, writer.image()) && reader.changed();
        for (size_t n; (n = raw->poll(in, sizeof in, false)) > 0;) {
            bus::Header h;
            std::memcpy(&h, in, sizeof h);
            if (expect_seq == 0) first_full = h.flags == bus::FLAG_FULL;
            counted = counted && h.seq == expect_seq++ && h.source == 5 && h.schema == 1;
            rules = rules && check::writer_rule_broken(in, n, sizeof(DeviceState)) == nullptr && other.on_message(in, n) &&
                    std::memcmp(other.image.data(), &writer.image(), sizeof(DeviceState)) == 0;
            if (h.flags == 0) { partial_bytes += n; ++partial_count; }
        }
    }
    std::printf("    writer: %" PRIu64 " whole images, %" PRIu64 " partial (%zu bytes on average; a whole image is %zu); reader: %" PRIu64
                " + %" PRIu64 ", rejected %" PRIu64 ", gaps %" PRIu64 "\n", writer.fulls(), writer.partials(),
                partial_count ? partial_bytes / partial_count : 0, sizeof(bus::Header) + sizeof(DeviceState), reader.fulls(),
                reader.partials(), reader.rejected(), reader.gaps());
    check(equal && reader.fulls() == 10 && reader.partials() == 990 && reader.rejected() == 0 && reader.gaps() == 0,
          "after every publish() the reader's copy equals the writer's image");
    check(rules && first_full && counted && writer.fulls() == 10 && writer.partials() == 990 && writer.failures() == 0,
          "the first message is a whole image, every 100th again; counter, source and schema are right; all messages obey 3.2");
    check(writer->head.cycle == 1000 && reader.last().head.cycle == 1000, "head.cycle counts the changes: 1,000");
}

void l2_writer_behaviour() {
    std::puts("\nL2  what publish() sends");
    uint8_t in[bus::MAX_MESSAGE];
    const auto count = [&](std::shared_ptr<MB_DDF::DDS::Subscriber>& raw, unsigned& fulls) {
        unsigned n = 0;
        fulls = 0;
        for (size_t size; (size = raw->poll(in, sizeof in, false)) > 0; ++n) fulls += (in[4] & bus::FLAG_FULL) != 0;
        return n;
    };
    bus::WriterOptions by_count;
    by_count.full_every_ms = 0;
    {
        auto raw = core().create_subscriber("local://selftest/l2a");
        bus::StateWriter<DeviceState> writer("local://selftest/l2a", 5, by_count);
        unsigned fulls = 0;
        bool ok = writer.publish() && count(raw, fulls) == 1 && fulls == 1;                 // first: whole image
        for (int i = 0; i < 20; ++i) ok = writer.publish() && ok;                           // nothing changed
        ok = ok && count(raw, fulls) == 0 && writer.unchanged() == 20 && writer->head.cycle == 0;
        writer->slow.mode = 2;
        ok = ok && writer.publish() && count(raw, fulls) == 1 && fulls == 0 && writer->head.cycle == 1;
        writer.request_full();
        ok = ok && writer.publish() && count(raw, fulls) == 1 && fulls == 1 && writer->head.cycle == 1;
        writer->slow.mode = 2;                                                              // written, but the same value
        ok = ok && writer.publish() && count(raw, fulls) == 0;
        check(ok, "first a whole image; nothing while nothing changes; a partial update per change; a whole image after "
                  "request_full(); head.cycle only moves when the content does");
    }
    {
        auto raw = core().create_subscriber("local://selftest/l2b");
        bus::WriterOptions full_only = by_count;
        full_only.partial = false;
        bus::StateWriter<DeviceState> writer("local://selftest/l2b", 5, full_only);
        unsigned fulls = 0;
        bool ok = true;
        for (int i = 0; i < 10; ++i) { if (i % 2) writer->fast.value[0] += 1; ok = writer.publish() && ok; }
        ok = ok && count(raw, fulls) == 10 && fulls == 10 && writer->head.cycle == 5;
        check(ok, "partial = false: every publish() sends the whole image");
    }
    {
        auto raw = core().create_subscriber("local://selftest/l2c");
        bus::WriterOptions by_time;
        by_time.full_every_messages = 0;
        by_time.full_every_ms = 50;
        bus::StateWriter<DeviceState> writer("local://selftest/l2c", 5, by_time);
        bus::StateReader<DeviceState> reader("local://selftest/l2c");
        uint32_t worst_silence = 0;
        const auto begin = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - begin < 500ms) {                         // the image never changes
            writer.publish();
            reader.read();
            worst_silence = std::max(worst_silence, reader.silent_ms());
            std::this_thread::sleep_for(2ms);
        }
        unsigned fulls = 0;
        const unsigned messages = count(raw, fulls);
        std::this_thread::sleep_for(300ms);                                                 // the writer has stopped
        const bool still_valid = reader.read() != nullptr;
        std::printf("    500 ms without a change, a whole image every 50 ms: %u messages, all whole images: %s; longest silence "
                    "seen by the reader %u ms; 300 ms after the last publish(): silent for %u ms\n", messages,
                    fulls == messages ? "yes" : "no", worst_silence, reader.silent_ms());
        check(messages >= 5 && messages <= 12 && fulls == messages && worst_silence < 200 && still_valid && reader.silent_ms() >= 290,
              "the interval by time repeats the whole image although nothing changes; silent_ms() shows a writer that stopped");
    }
    {
        bus::StateWriter<WithDefaults> writer("local://selftest/l2d", 5);
        bus::StateReader<WithDefaults> reader("local://selftest/l2d");
        auto raw = core().create_subscriber("local://selftest/l2d");
        bool ok = writer->mode == 7 && writer->gain == 1.5 && writer->tag == 0x1234 && writer.publish();
        const size_t n = raw->poll(in, sizeof in, false);
        const uint8_t expected[24] = {7, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xF8, 0x3F, 0x34, 0x12, 0, 0, 0, 0, 0, 0};
        ok = ok && n == 16 + 24 && std::memcmp(in + 16, expected, 24) == 0;
        const WithDefaults* copy = reader.read();
        ok = ok && copy != nullptr && copy->mode == 7 && copy->gain == 1.5 && reader.last().tag == 0x1234;
        check(ok, "an image type with default values starts with them, and the bytes the compiler adds for alignment are sent as 0");
    }
}

void l3_late_and_lapped() {
    std::puts("\nL3  readers that start late or fall behind (64 KiB ring)");
    bus::WriterOptions by_count;
    by_count.full_every_ms = 0;
    {
        const std::string topic = "local://selftest/l3a";
        bus::StateWriter<DeviceState> writer(topic, 5, by_count);                           // whole image every 100
        unsigned valid = 0, total = 0;
        for (uint32_t i = 1; i <= 3000; ++i) {
            fill(writer.image(), i);
            writer.publish();
            if (i > 2000 && i % 7 == 0) {
                bus::StateReader<DeviceState> late(topic);
                const DeviceState* copy = late.read();
                ++total;
                valid += copy != nullptr && same(*copy, writer.image());
            }
        }
        std::printf("    %u readers created while the writer runs: %u have the right copy after their first read()\n", total, valid);
        check(total > 100 && valid == total, "a late reader is usable at once: the messages kept by the topic contain a whole image");
    }
    {
        const std::string topic = "local://selftest/l3b";
        bus::WriterOptions never = by_count;
        never.full_every_messages = 0;                                                      // no repetition at all
        bus::StateWriter<DeviceState> writer(topic, 5, never);
        bus::StateReader<DeviceState> reader(topic);
        fill(writer.image(), 1);
        writer->slow.mode = 3;
        writer.publish();
        bool ok = reader.read() != nullptr;
        for (uint32_t i = 2; i <= 2000; ++i) { fill(writer.image(), i); writer.publish(); }  // far more than the ring holds
        const DeviceState* copy = reader.read();
        ok = ok && copy == nullptr && !reader.valid() && reader.gaps() == 1;
        bus::StateReader<DeviceState> late(topic);
        ok = ok && late.read() == nullptr && late.without_full() > 100;
        std::printf("    reader that did not read while 1,999 messages arrived: read() = %s, gaps %" PRIu64 "; a late reader: %s\n",
                    copy ? "copy" : "nullptr", reader.gaps(), late.valid() ? "valid" : "not valid");
        writer.request_full();
        writer.publish();
        const DeviceState* again = reader.read();
        const DeviceState* late_copy = late.read();
        ok = ok && again != nullptr && same(*again, writer.image()) && late_copy != nullptr && same(*late_copy, writer.image());
        check(ok, "a reader that fell behind and a late reader without a whole image get nullptr, and the right copy after the next "
                  "whole image");
    }
    {   // After an overrun MB_DDF's poll() sometimes returns 0 although newer messages are there (about 3 of 100 times).
        const std::string topic = "local://selftest/l3c", event_topic = "local://selftest/l3d";
        bus::StateWriter<DeviceState> writer(topic, 5, by_count);
        bus::StateReader<DeviceState> reader(topic);
        bus::EventWriter sender(event_topic, 5);
        bus::EventReader events(event_topic);
        bus::Event e;
        std::mt19937 random(21);
        unsigned state_behind = 0, events_behind = 0;
        uint32_t i = 0;
        for (int round = 0; round < 1000; ++round) {
            for (int burst = 900 + static_cast<int>(random() % 600); burst > 0; --burst) {
                fill(writer.image(), ++i);
                if (random() % 3 == 0) writer->slow.counter = i;
                writer.publish();
                const uint64_t body[8] = {i};
                if (random() % 2) sender.send(0x0100, bus::Level::Info, body[0]); else sender.send(0x0101, bus::Level::Info, body);
            }
            const DeviceState* copy = reader.read();
            state_behind += copy == nullptr || !same(*copy, writer.image());
            uint32_t last = 0;
            while (events.next(e)) std::memcpy(&last, e.body, sizeof last);
            events_behind += last != i;
        }
        std::printf("    1,000 overruns: a state reader that was not up to date after read(): %u; an event reader that stopped before the "
                    "newest event: %u\n", state_behind, events_behind);
        check(state_behind == 0 && events_behind == 0 && reader.gaps() + reader.fulls() > 1000 && events.lost() > 100000,
              "a reader that was overrun reads everything the topic still holds in one call");
    }
}

void l4_mismatch() {
    std::puts("\nL4  readers that do not fit the writer, other writers, foreign messages");
    {
        const std::string topic = "local://selftest/l4a";
        bus::StateWriter<DeviceState> writer(topic, 5);
        bus::StateReader<DeviceStateSchema2> other_schema(topic);
        bus::StateReader<DeviceStateV2> needs_more(topic);
        bus::StateReader<Blob<40>> shorter(topic);
        bool ok = true;
        for (uint32_t i = 1; i <= 300; ++i) {
            fill(writer.image(), i);
            if (i % 10 == 0) writer->config.limit[3] = static_cast<float>(i);            // behind the 40 bytes of `shorter`
            writer.publish();
            ok = ok && other_schema.read() == nullptr && needs_more.read() == nullptr;
            const Blob<40>* copy = shorter.read();
            ok = ok && copy != nullptr && std::memcmp(copy, &writer.image(), 40) == 0;
        }
        check(ok && other_schema.rejected() == 300 && needs_more.rejected() == 300 && shorter.rejected() == 0 && shorter.gaps() == 0,
              "another schema or a longer image: never usable; a reader with a shorter (older) image works on its part");
    }
    {
        const std::string topic = "local://selftest/l4b";
        bus::StateWriter<DeviceState> a(topic, 5), b(topic, 6);                           // two writers: not for StateReader
        bus::StateReader<DeviceState> reader(topic);
        std::mt19937 random(3);
        unsigned usable = 0, mixed = 0, none = 0;
        for (uint32_t i = 1; i <= 5000; ++i) {
            auto& w = random() % 2 ? a : b;
            w->fast.value[random() % 3] = i;
            if (random() % 20 == 0) w->slow.counter = i;
            w.publish();
            if (const DeviceState* copy = reader.read()) {
                ++usable;
                mixed += !same(*copy, a.image()) && !same(*copy, b.image());
            } else {
                ++none;
            }
        }
        std::printf("    two writers on one state topic, 5,000 updates: copy usable %u times, nullptr %u times, a mix of both "
                    "images: %u\n", usable, none, mixed);
        check(mixed == 0 && none > 1000 && reader.gaps() > 10, "two writers are noticed (gaps, nullptr); the copy is never a mix of them");
    }
    {
        const std::string topic = "local://selftest/l4d";
        bus::WriterOptions whole;
        whole.partial = false;
        bus::StateReader<DeviceState> reader(topic);
        bool ok = true;
        for (uint32_t start = 1; start <= 3; ++start) {                                     // one writer that starts again twice
            bus::StateWriter<DeviceState> writer(topic, 5, whole);
            fill(writer.image(), start);
            ok = writer.publish() && reader.read() != nullptr && ok;
        }
        ok = ok && reader.source_changes() == 0;
        bus::StateWriter<DeviceState> a(topic, 5, whole), b(topic, 6, whole);
        for (uint32_t i = 1; i <= 10; ++i) {
            ok = a.publish() && reader.read() != nullptr && b.publish() && reader.read() != nullptr && ok;
        }
        check(ok && reader.source_changes() == 19 && reader.gaps() == 0,
              "two writers that only send whole images: StateReader stays usable, source_changes() shows the changes between them; "
              "a writer that starts again is not counted");
    }
    {
        const std::string topic = "local://selftest/l4c";
        bus::StateWriter<DeviceState> writer(topic, 5);
        bus::StateReader<DeviceState> reader(topic);
        auto foreign = core().create_publisher(topic);
        bus::EventWriter wrong_kind(topic, 7);
        fill(writer.image(), 1);
        writer.publish();
        bool ok = reader.read() != nullptr;
        const uint8_t junk[40] = {1, 2, 3, 4, 5};
        foreign->publish(junk, sizeof junk);
        ok = ok && reader.read() == nullptr && reader.rejected() == 1;
        writer.request_full();
        writer.publish();
        ok = ok && reader.read() != nullptr;
        wrong_kind.text(bus::Level::Info, "an event on a state topic");
        ok = ok && reader.read() == nullptr && reader.rejected() == 2;
        fill(writer.image(), 2);
        writer.publish();                                                                  // a partial update: not enough
        ok = ok && reader.read() == nullptr;
        writer.request_full();
        writer.publish();
        const DeviceState* copy = reader.read();
        ok = ok && copy != nullptr && same(*copy, writer.image());
        check(ok, "a foreign message or an event on a state topic makes the copy unusable until the next whole image");
    }
}

void l5_sizes() {
    std::puts("\nL5  the largest and the smallest image over MB_DDF");
    bus::StateWriter<Blob<4096>> big_writer("local://selftest/l5big", 5);
    bus::StateReader<Blob<4096>> big_reader("local://selftest/l5big");
    bus::StateWriter<Blob<1>> tiny_writer("local://selftest/l5tiny", 5);
    bus::StateReader<Blob<1>> tiny_reader("local://selftest/l5tiny");
    std::mt19937 random(5);
    bool ok = true;
    for (int i = 0; i < 400; ++i) {
        for (int k = random() % 4; k > 0; --k) big_writer->bytes[random() % 4096] = static_cast<uint8_t>(random());
        if (i % 97 == 0) for (auto& b : big_writer->bytes) b = static_cast<uint8_t>(random());
        tiny_writer->bytes[0] = static_cast<uint8_t>(i);
        ok = big_writer.publish() && tiny_writer.publish() && ok;
        const auto* big = big_reader.read();
        const auto* tiny = tiny_reader.read();
        ok = ok && big != nullptr && same(*big, big_writer.image()) && tiny != nullptr && tiny->bytes[0] == static_cast<uint8_t>(i);
    }
    check(ok && big_writer.partials() > 200 && big_writer.fulls() >= 5 && tiny_writer.partials() == 0,
          "4096 bytes: partial updates; 1 byte: always the whole image (a partial update would not be shorter)");
}

void l6_events() {
    std::puts("\nL6  events");
    const std::string topic = "local://selftest/event";
    bus::EventWriter a(topic, 5), b(topic, 6);
    bool ok = a.send(EVENT_FAULT, bus::Level::Error, FaultEvent{1, 0});                     // before any reader exists
    bus::EventReader reader(topic);
    bus::Event e;
    ok = ok && !reader.next(e);
    ok = ok && a.send(EVENT_FAULT, bus::Level::Error, FaultEvent{0x30, 0}) && b.text(bus::Level::Info, "calibration done") &&
         a.send(0x0101, bus::Level::Warning) && b.send(0x0200, bus::Level::Critical, Demo32{{1, 2, 3, 4}}, 3);
    FaultEvent fault{};
    Demo32 demo{};
    Blob<4> prefix{};
    ok = ok && reader.next(e) && e.source == 5 && e.number == EVENT_FAULT && e.level == bus::Level::Error && !e.is_text &&
         e.size == 8 && e.get(fault) && fault.fault_bits == 0x30 && e.seq == 1 && e.schema == 1 && e.text().empty();
    ok = ok && e.get(prefix) && prefix.bytes[0] == 0x30 && !e.get(demo);                    // longer body: front part; shorter: no
    ok = ok && reader.next(e) && e.source == 6 && e.is_text && e.number == 0 && e.level == bus::Level::Info &&
         e.text() == "calibration done" && !e.get(fault);
    ok = ok && reader.next(e) && e.source == 5 && e.number == 0x0101 && e.level == bus::Level::Warning && e.size == 0 && !e.get(fault);
    ok = ok && reader.next(e) && e.source == 6 && e.number == 0x0200 && e.level == bus::Level::Critical && e.schema == 3 &&
         e.get(demo) && demo.w[3] == 4;
    ok = ok && !reader.next(e) && reader.lost() == 0 && reader.rejected() == 0;
    check(ok, "events with a body, without one and as text arrive in order with number, level, sender, schema and body; the one "
              "sent before the reader existed does not");

    bus::EventReader history(topic, bus::EventStart::History);
    unsigned old = 0;
    while (history.next(e)) ++old;
    bus::EventReader fresh(topic);
    check(old == 5 && !fresh.next(e), "EventStart::History also reads the 5 events the topic still holds; the default does not");

    ok = !a.send(0, bus::Level::Info) && !a.send(255, bus::Level::Info, fault) && !a.send(0x0100, static_cast<bus::Level>(9)) &&
         !a.send(0x0100, static_cast<bus::Level>(0)) && !reader.next(e);
    const std::string long_line(300, 'x');
    ok = ok && a.text(bus::Level::Warning, long_line) && reader.next(e) && e.text().size() == 240 && e.seq == 3;
    ok = ok && a.text(bus::Level::Info, std::string("tab\there \xE4\xB8\xAD")) && reader.next(e) && e.text() == "tab?here ???";
    ok = ok && a.text(bus::Level::Info, "") && reader.next(e) && e.is_text && e.size == 0;
    check(ok, "numbers below 256 and levels outside 1..4 are refused; text is cut at 240 bytes and other characters become '?'");

    // Loss and malformed messages, sent by hand as a third sender.
    auto raw = core().create_publisher(topic);
    const auto put = [&](const std::vector<uint8_t>& m) { return raw->publish(m.data(), m.size()); };
    const FaultEvent f{7, 0};
    put(raw_event(0, 9, 100, 0x0300, 2, &f, sizeof f));
    put(raw_event(0, 9, 104, 0x0300, 2, &f, sizeof f));                                     // 101..103 are missing
    put(raw_event(0, 9, 0, 0x0300, 2, &f, sizeof f));                                       // the sender started again
    ok = reader.next(e) && e.lost_before == 0 && reader.next(e) && e.lost_before == 3 && reader.next(e) && e.lost_before == 0 &&
         reader.lost() == 3;
    put(raw_event(bus::FLAG_TEXT, 9, 1, 0, 1, "line\nbreak", 10));
    put(raw_event(bus::FLAG_TEXT, 9, 2, 0, 1, long_line.data(), 241));
    put(raw_event(bus::FLAG_FULL, 9, 3, 0x0300, 2, &f, sizeof f));
    put(raw_event(0x40, 9, 4, 0x0300, 2, &f, sizeof f));
    put(raw_event(0, 9, 5, 0x0300, 0, &f, sizeof f));
    put(raw_event(0, 9, 6, 0x0300, 5, &f, sizeof f));
    put(raw_event(0, 9, 7, 0x0300, 2, &f, sizeof f, bus::KIND_STATE));
    put(raw_event(0, 9, 8, 0x0300, 2, &f, sizeof f, bus::KIND_EVENT, 2));
    const uint8_t stub[7] = {0x4D, 0x42, 1, 2, 0, 9, 0};
    raw->publish(stub, sizeof stub);
    put(raw_event(bus::FLAG_TEXT, 9, 9, 0, 1, long_line.data(), 240));
    ok = ok && reader.next(e) && e.is_text && e.size == 240 && e.seq == 9 && !reader.next(e) && reader.rejected() == 9;
    check(ok, "a jump of a sender's counter is reported as lost events, a restart of the sender is not; nine malformed events "
              "(line break, 241 bytes, wrong flags, level, kind, version, too short) are dropped");

    // wait(): the time limit, and waking up for an event sent by another thread.
    auto t0 = std::chrono::steady_clock::now();
    const bool nothing = !reader.wait(e, 60);
    const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    std::thread sender([&] { std::this_thread::sleep_for(50ms); b.send(0x0400, bus::Level::Info); });
    t0 = std::chrono::steady_clock::now();
    const bool got = reader.wait(e, 5000) && e.number == 0x0400;
    const auto woke = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    sender.join();
    std::printf("    wait(60) without an event returned after %lld ms; wait(5000) returned %lld ms after the start, the event was sent "
                "after 50 ms\n", static_cast<long long>(waited), static_cast<long long>(woke));
    check(nothing && waited >= 55 && waited < 1000 && got && woke >= 40 && woke < 2000, "wait() keeps its time limit and wakes up for a new event");
}

void l7_state_wait() {
    std::puts("\nL7  StateReader::wait()");
    const std::string topic = "local://selftest/l7";
    bus::StateWriter<DeviceState> writer(topic, 5);
    bus::StateReader<DeviceState> reader(topic);
    auto t0 = std::chrono::steady_clock::now();
    const bool none = reader.wait(60) == nullptr && !reader.changed();
    const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    std::thread other([&] { std::this_thread::sleep_for(50ms); writer->slow.mode = 2; writer.publish(); });
    t0 = std::chrono::steady_clock::now();
    const DeviceState* copy = reader.wait(5000);
    const auto woke = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    other.join();
    const bool got = copy != nullptr && copy->slow.mode == 2 && reader.changed();
    t0 = std::chrono::steady_clock::now();
    const bool kept = reader.wait(60) != nullptr && !reader.changed();                     // still usable, nothing new
    const auto again = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    check(none && waited >= 55 && waited < 1000 && got && woke >= 40 && woke < 2000 && kept && again >= 55,
          "wait() returns nullptr after its time limit while there is no data, the copy as soon as a message arrives, and the "
          "unchanged copy after the limit when nothing new came");
}

// Raw bytes of a state message, published by hand.
void put(MB_DDF::DDS::Publisher& raw, const std::vector<uint8_t>& message) { raw.publish(message.data(), message.size()); }

void l9_several_writers() {
    std::puts("\nL9  a state topic with several writers: MultiStateReader (document 3.8)");
    constexpr uint32_t ANY = 0xFFFFFFFFu;
    {   // Four writers in random order, and a reader that stalls now and then so that the ring overwrites messages.
        const std::string topic = "local://selftest/l9a";
        std::vector<std::unique_ptr<bus::StateWriter<Checked>>> writers;
        for (uint8_t source : {uint8_t{1}, uint8_t{5}, uint8_t{6}, uint8_t{254}}) {
            writers.push_back(std::make_unique<bus::StateWriter<Checked>>(topic, source));
        }
        const int listed[] = {5, 6, 254};                                                   // 1 is left out
        bus::MultiStateReader<Checked> reader(topic, {5, 6, 254});
        auto raw = core().create_subscriber(topic);
        std::vector<check::Reader> other(3, check::Reader(1, sizeof(Checked)));
        uint8_t in[bus::MAX_MESSAGE];
        std::mt19937 random(17);
        uint64_t wrong = 0, usable = 0, total = 0, disagree = 0, outsiders = 0, raw_outsiders = 0;
        for (int round = 0; round < 6000; ++round) {
            const int burst = random() % 200 == 0 ? 1500 : 1 + static_cast<int>(random() % 4);
            for (int i = 0; i < burst; ++i) {
                const size_t w = random() % 4;
                outsiders += w == 0;
                writers[w]->image().word[random() % 126] = (uint64_t{random()} << 32) | random();
                writers[w]->publish();
            }
            reader.read();
            for (int zeros = 0; zeros < 20;) {                                              // see L3: one 0 is not the end
                const size_t n = raw->poll(in, sizeof in, false);
                if (n == 0) { ++zeros; continue; }
                bus::Header h;
                std::memcpy(&h, in, sizeof h);
                raw_outsiders += h.source == 1;
                for (size_t k = 0; k < 3; ++k) if (h.source == listed[k]) other[k].on_message(in, n);
            }
            for (size_t k = 0; k < 3; ++k) {
                const Checked* copy = reader.get(listed[k], ANY);
                ++total;
                usable += copy != nullptr;
                wrong += copy != nullptr && !same(*copy, writers[k + 1]->image());
                disagree += (copy != nullptr) != other[k].valid();
            }
        }
        const uint64_t gaps = reader.gaps(5) + reader.gaps(6) + reader.gaps(254);
        std::printf("    4 writers, 3 of them read: %" PRIu64 " looks at a copy, usable %" PRIu64 ", not the writer's image %" PRIu64
                    ", the independent readers disagree %" PRIu64 "; gaps %" PRIu64 ", messages of the fourth %" PRIu64 " of %" PRIu64
                    "\n", total, usable, wrong, disagree, gaps, reader.others(), outsiders);
        check(wrong == 0 && disagree == 0 && gaps > 10 && usable > total / 2 && usable < total && reader.others() == raw_outsiders &&
                  reader.others() > 1000 && reader.rejected() == 0,
              "every copy is the image of its own writer or not usable; writers that are not listed are counted and change nothing");
    }
    {   // The main stops, the standby goes on, the main comes back.
        const std::string topic = "local://selftest/l9b";
        auto main_writer = std::make_unique<bus::StateWriter<DeviceState>>(topic, 5);
        bus::StateWriter<DeviceState> standby(topic, 6);
        bus::MultiStateReader<DeviceState> reader(topic, {5, 6});
        uint32_t step = 0;
        const auto run = [&](int ms, bool with_main) {
            const auto begin = std::chrono::steady_clock::now();
            while (std::chrono::steady_clock::now() - begin < std::chrono::milliseconds(ms)) {
                ++step;
                if (with_main) { fill(main_writer->image(), step); (*main_writer)->slow.mode = 1; main_writer->publish(); }
                fill(standby.image(), step);
                standby->slow.mode = 2;
                standby.publish();
                reader.read();
                std::this_thread::sleep_for(2ms);
            }
        };
        run(50, true);
        const DeviceState* a = reader.get(5, 1000);
        const DeviceState* b = reader.get(6, 1000);
        bool ok = a != nullptr && a->slow.mode == 1 && same(*a, main_writer->image()) && b != nullptr && b->slow.mode == 2 &&
                  same(*b, standby.image()) && a != b && reader.silent_ms(5) < 1000 && reader.changed(5) && reader.changed(6);
        run(400, false);                                                                    // the main has stopped
        const uint32_t silent = reader.silent_ms(5);
        ok = ok && silent >= 395 && silent < 5000 && reader.get(5, 300) == nullptr && !reader.changed(5) &&
             reader.get(5, ANY) != nullptr && reader.get(6, 300) != nullptr && reader.get(6, 300)->slow.mode == 2;
        main_writer.reset();
        main_writer = std::make_unique<bus::StateWriter<DeviceState>>(topic, 5);             // starts again: counter from 0
        run(50, true);
        ok = ok && reader.get(5, 300) != nullptr && same(*reader.get(5, 300), main_writer->image()) && reader.gaps(5) == 0;
        std::printf("    the main silent for %u ms: no longer returned with a limit of 300 ms, the standby is\n", silent);
        check(ok, "a writer that stopped: its copy is not returned once the limit has passed; the other one is not affected; it is "
                  "back with its first message after a restart");
    }
    {   // Messages of unknown age never make a stopped writer look alive.
        const std::string topic = "local://selftest/l9c";
        {
            bus::StateWriter<DeviceState> gone(topic, 5);
            gone->slow.mode = 1;
            gone.publish();
        }
        bus::StateWriter<DeviceState> alive(topic, 6);
        alive->slow.mode = 2;
        alive.publish();
        bus::MultiStateReader<DeviceState> reader(topic, {5, 6});
        bool ok = reader.silent_ms(5) == ANY && reader.get(5, ANY) == nullptr;
        reader.read();                                                                      // messages from before the reader
        ok = ok && reader.get(5, ANY) != nullptr && reader.get(5, ANY - 1) == nullptr && reader.get(6, ANY - 1) == nullptr &&
             reader.silent_ms(5) == ANY && reader.changed(5);
        alive->slow.counter = 1;
        alive.publish();
        reader.read();
        ok = ok && reader.get(5, ANY - 1) == nullptr && reader.get(6, 1000) != nullptr && reader.get(6, 1000)->slow.counter == 1;
        check(ok, "a new reader: the messages the topic still holds fill the copies, but do not count as a sign of life");
        std::this_thread::sleep_for(1ms);
        alive->slow.counter = 2;
        alive.publish();                                                                    // and then nothing for 200 ms
        std::this_thread::sleep_for(200ms);
        reader.read();
        const uint32_t silent = reader.silent_ms(6);
        ok = reader.changed(6) && silent >= 199 && reader.get(6, 150) == nullptr && reader.get(6, ANY) != nullptr &&
             reader.get(6, ANY)->slow.counter == 2;
        alive->slow.counter = 3;
        alive.publish();
        reader.read();
        ok = ok && reader.silent_ms(6) < 150 && reader.get(6, 150) != nullptr && reader.get(6, 150)->slow.counter == 3;
        std::printf("    a reader that paused for 200 ms: a message from the start of the pause counts as %u ms old\n", silent);
        check(ok, "a reader that paused: a message it finds afterwards counts from before the pause, not as just sent");
    }
    {   // Which copies a bad message makes unusable.
        const std::string topic = "local://selftest/l9d";
        bus::StateWriter<DeviceState> a(topic, 5), b(topic, 6);
        bus::MultiStateReader<DeviceState> reader(topic, {5, 6});
        auto raw = core().create_publisher(topic);
        const auto both = [&] { a.request_full(); b.request_full(); a.publish(); b.publish(); reader.read();
                                return reader.get(5, ANY) != nullptr && reader.get(6, ANY) != nullptr; };
        const auto after = [&](const std::vector<uint8_t>& m) { put(*raw, m); reader.read();
                                                                return (reader.get(5, ANY) != nullptr ? 1 : 0) + (reader.get(6, ANY) != nullptr ? 2 : 0); };
        check::Writer hand(6, 1, 80);
        auto of_six = hand.full();
        of_six.pop_back();                                                                  // a whole image cut by one byte
        auto stranger = of_six;
        stranger[5] = 9;
        bool ok = both() && after(of_six) == 1 && both() && after(stranger) == 3 && reader.others() == 1;
        ok = ok && after(raw_event(bus::FLAG_TEXT, 6, 0, 0, 1, "x", 1)) == 1 && both();      // an event of the program of source 6
        ok = ok && after(std::vector<uint8_t>(of_six.begin(), of_six.begin() + 15)) == 0 && both();
        auto version = of_six;
        version[2] = 2;
        ok = ok && after(version) == 0 && both() && reader.rejected() == 4;
        auto magic = of_six;
        magic[0] = 0;
        ok = ok && after(magic) == 0 && reader.rejected() == 5;
        check(ok, "a bad message of a known writer makes only its copy unusable, one of an unlisted sender none, one whose sender "
                  "cannot be told (too short, other magic or version) all of them");
    }
    {   // wait() returns for any of the writers.
        const std::string topic = "local://selftest/l9e";
        bus::StateWriter<DeviceState> a(topic, 5), b(topic, 6);
        bus::MultiStateReader<DeviceState> reader(topic, {5, 6});
        a.publish();
        b.publish();
        auto t0 = std::chrono::steady_clock::now();
        reader.wait(3000);                                                                  // messages are there: no waiting
        bool ok = reader.changed(5) && reader.changed(6) && std::chrono::steady_clock::now() - t0 < 2s;
        t0 = std::chrono::steady_clock::now();
        reader.wait(60);
        const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        ok = ok && !reader.changed(5) && !reader.changed(6) && waited >= 55 && waited < 1000;
        std::thread other([&] { std::this_thread::sleep_for(50ms); b->slow.mode = 3; b.publish(); });
        t0 = std::chrono::steady_clock::now();
        reader.wait(5000);
        const auto woke = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        other.join();
        ok = ok && !reader.changed(5) && reader.changed(6) && reader.get(6, 1000) != nullptr && reader.get(6, 1000)->slow.mode == 3 &&
             woke >= 40 && woke < 2000;
        check(ok, "wait() does not wait when messages are there, keeps its time limit, and returns as soon as a message of either writer arrives");
    }
    {
        using Reader = bus::MultiStateReader<Demo32>;
        const std::string topic = "local://selftest/l9f";
        bool ok = Reader(topic, {5}).ok() && Reader(topic, {0, 254}).ok() && !Reader(topic, {}).ok() && !Reader(topic, {5, 6, 5}).ok() &&
                  !Reader(topic, {5, 255}).ok() && !Reader(topic, {-1}).ok() && !Reader(topic, {261}).ok() && !Reader("Bad name", {5}).ok();
        Reader closed(topic, {5, 5});
        closed.read();
        closed.wait(1);
        ok = ok && closed.get(5, ANY) == nullptr && !closed.changed(5) && closed.silent_ms(5) == ANY;
        bus::StateWriter<Demo32> writer(topic, 5);
        Reader reader(topic, {5, 6});
        writer.publish();
        reader.read();
        ok = ok && reader.get(5, ANY) != nullptr && reader.get(6, ANY) == nullptr && reader.get(7, ANY) == nullptr &&
             reader.get(-1, ANY) == nullptr && reader.get(261, ANY) == nullptr && reader.silent_ms(7) == ANY && reader.gaps(7) == 0;
        check(ok, "an empty list, a source twice, 255, negative and larger numbers are refused; get() of a source that is not listed is nullptr");
    }
}

void l10_nan() {
    std::puts("\nL10 NaN in images and events (document 5.1)");
    const uint64_t patterns[] = {0x7FF8000000000000ull, 0xFFF8000000000000ull, 0x7FF8000000001234ull, 0x7FF0000000000001ull};
    bus::WriterOptions options;
    options.full_every_ms = 0;
    bus::StateWriter<DeviceState> writer("local://selftest/l10", 5, options);
    bus::StateReader<DeviceState> reader("local://selftest/l10");
    bool ok = writer.publish() && reader.read() != nullptr;
    for (const uint64_t pattern : patterns) {                                               // the last one is a signalling NaN
        std::memcpy(&writer->fast.value[1], &pattern, sizeof pattern);
        ok = ok && writer.publish();
        const DeviceState* copy = reader.read();
        uint64_t got = 0;
        if (copy != nullptr) std::memcpy(&got, &copy->fast.value[1], sizeof got);
        ok = ok && copy != nullptr && got == pattern && std::isnan(copy->fast.value[1]) && copy->fast.value[0] == 0.0;
    }
    ok = ok && writer.partials() == 4 && writer->head.cycle == 4;
    for (int i = 0; i < 50; ++i) ok = writer.publish() && ok;                               // the NaN stays: nothing changed
    ok = ok && writer.partials() == 4 && writer.fulls() == 1 && writer.unchanged() == 50 && writer->head.cycle == 4;
    writer->fast.value[1] = 2.5;
    ok = ok && writer.publish() && reader.read() != nullptr && reader.last().fast.value[1] == 2.5 && writer->head.cycle == 5;
    bus::EventReader events("local://selftest/l10e");
    bus::EventWriter sender("local://selftest/l10e", 5);
    bus::Event e;
    double value = 0;
    ok = ok && sender.send(0x0100, bus::Level::Info, std::nan("")) && events.next(e) && e.get(value) && std::isnan(value);
    check(ok, "NaN arrives bit for bit in whole images, partial updates and events; a NaN that stays the same is not a change");
}

void l8_names() {
    std::puts("\nL8  what the constructors refuse");
    const char* good[] = {"local://selftest/n1", "local://a", "net://selftest/n_2/x", "x1://y_2/z3"};
    const char* bad[] = {"", "local://", "://x", "local:/x", "nolocal", "Local://x", "local://Device", "local://a b", "local://a//b",
                         "local:///a", "local://a/", "local://a-b", "local://\xE4\xB8\xAD", "lo cal://x"};
    bool ok = true;
    for (const char* name : good) ok = bus::EventWriter(name, 5).ok() && ok;
    for (const char* name : bad) {
        ok = ok && !bus::EventWriter(name, 5).ok() && !bus::EventReader(name).ok() && !bus::StateWriter<Demo32>(name, 5).ok() &&
             !bus::StateReader<Demo32>(name).ok();
    }
    const std::string longest = "local://" + std::string(55, 'x');
    ok = ok && longest.size() == 63 && bus::EventWriter(longest, 5).ok() && !bus::EventWriter(longest + "y", 5).ok();
    check(ok, "names: lower-case letters, digits and _ in domain://path, / between the parts of the path, at most 63 bytes");
    bus::StateWriter<Demo32> writer("local://selftest/n3", 255);
    bus::EventWriter events("local://selftest/n4", 255);
    bus::StateReader<Demo32> reader("Bad name");
    bus::EventReader event_reader("Bad name");
    bus::Event e;
    writer->w[0] = 1;
    ok = !writer.ok() && !writer.publish() && !events.ok() && !events.send(0x0100, bus::Level::Info) &&
         !events.text(bus::Level::Info, "x") && !reader.ok() && reader.read() == nullptr && reader.wait(1) == nullptr &&
         !event_reader.ok() && !event_reader.next(e) && !event_reader.wait(e, 1) && bus::StateWriter<Demo32>("local://selftest/n5", 0).ok() &&
         bus::StateWriter<Demo32>("local://selftest/n6", 254).ok();
    check(ok, "source 255 is refused, 0 and 254 are accepted; objects that are not ok() do nothing and return false or nullptr");
}

// ---- two processes (each is one run of this program, started by the run script) -------------------------------
// The writer changes a few words of a 1 KiB image as fast as it can and keeps `sum` right. The reader stalls now and
// then, so that the ring overwrites messages it has not read. Whatever read() returns must be an image that existed.
int stress_writer(const std::string& topic, int seconds) {
    bus::StateWriter<Checked> writer(topic, 5);
    if (!writer.ok()) return 3;
    std::mt19937 random(static_cast<uint32_t>(getpid()));
    writer->head.status = bus::IMAGE_OK;
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    uint64_t updates = 0;
    while (std::chrono::steady_clock::now() < end) {
        for (int burst = 0; burst < 100; ++burst, ++updates) {
            for (unsigned k = random() % 6; k > 0; --k) {
                uint64_t& word = writer->word[random() % 126];
                const uint64_t value = (uint64_t{random()} << 32) | random();
                writer->sum += value - word;
                word = value;
            }
            if (!writer.publish()) return 4;
        }
        if (random() % 20 == 0) std::this_thread::sleep_for(1ms);
    }
    std::printf("    writer process: %" PRIu64 " updates, %" PRIu64 " whole images, %" PRIu64 " partial\n", updates, writer.fulls(),
                writer.partials());
    return 0;
}

int stress_reader(const std::string& topic, int seconds) {
    bus::StateReader<Checked> reader(topic);
    if (!reader.ok()) return 3;
    std::mt19937 random(static_cast<uint32_t>(getpid()) * 31u);
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    uint64_t reads = 0, usable = 0, torn = 0, backwards = 0;
    uint32_t last_cycle = 0;
    while (std::chrono::steady_clock::now() < end) {
        ++reads;
        if (const Checked* copy = reader.read()) {
            ++usable;
            uint64_t sum = 0;
            for (uint64_t w : copy->word) sum += w;
            torn += sum != copy->sum;
            backwards += static_cast<int32_t>(copy->head.cycle - last_cycle) < 0;
            last_cycle = copy->head.cycle;
        }
        if (random() % 50 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(5 + random() % 40));   // falls behind
        else std::this_thread::sleep_for(200us);
    }
    std::printf("    reader process: read() %" PRIu64 " times, usable %" PRIu64 ", torn %" PRIu64 ", cycle going backwards %" PRIu64
                "; took %" PRIu64 " whole + %" PRIu64 " partial, fell behind %" PRIu64 " times\n", reads, usable, torn, backwards,
                reader.fulls(), reader.partials(), reader.gaps());
    return (torn == 0 && backwards == 0 && usable > 50 && reader.gaps() >= 1 && reader.partials() > 100) ? 0 : 5;
}

// ---- main and standby as two processes; the run script kills the main (kill -9) and starts it again --------------
// Every writer updates its image every millisecond; the sum of the image is right, and head.status carries its source number.
int paced_writer(const std::string& topic, int seconds, int source) {
    bus::StateWriter<Checked> writer(topic, static_cast<uint8_t>(source));
    if (!writer.ok()) return 3;
    std::mt19937 random(static_cast<uint32_t>(getpid()));
    writer->head.status = static_cast<uint16_t>(bus::IMAGE_OK | source << 8);
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    while (std::chrono::steady_clock::now() < end) {
        uint64_t& word = writer->word[random() % 126];
        const uint64_t value = (uint64_t{random()} << 32) | random();
        writer->sum += value - word;
        word = value;
        if (!writer.publish()) return 4;
        std::this_thread::sleep_for(1ms);
    }
    return 0;
}

// Takes the main (5) while it is there, else the standby (6). Expects: main, standby, main again.
int failover_reader(const std::string& topic, int seconds) {
    constexpr uint32_t LIMIT = 300;
    bus::MultiStateReader<Checked> reader(topic, {5, 6});
    if (!reader.ok()) return 3;
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    uint64_t from_main = 0, from_standby = 0, bad = 0;
    std::string order;
    auto last = std::chrono::steady_clock::now();
    long long without = 0;                                       // the longest time without any usable copy, after the first one
    while (std::chrono::steady_clock::now() < end) {
        reader.read();
        int used = 5;
        const Checked* copy = reader.get(5, LIMIT);
        if (copy == nullptr) { used = 6; copy = reader.get(6, LIMIT); }
        const auto now = std::chrono::steady_clock::now();
        if (copy != nullptr) {
            uint64_t sum = 0;
            for (uint64_t w : copy->word) sum += w;
            bad += sum != copy->sum || copy->head.status >> 8 != used;
            ++(used == 5 ? from_main : from_standby);
            if (order.empty() || order.back() != '0' + used) order += static_cast<char>('0' + used);
            if (order.size() > 1 || from_main > 1) {
                without = std::max(without, static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(now - last).count()));
            }
            last = now;
        }
        std::this_thread::sleep_for(1ms);
    }
    std::printf("    failover reader: used the main %" PRIu64 " times, the standby %" PRIu64 " times, in the order %s; images that were not "
                "whole or not of the chosen writer: %" PRIu64 "; longest time without a usable copy %lld ms (limit of silence %u ms)\n",
                from_main, from_standby, order.c_str(), bad, without, LIMIT);
    return bad == 0 && order == "565" && from_main > 100 && from_standby > 100 ? 0 : 5;
}

// ---- publish() fails (run with a 9 KiB ring: 704 bytes for messages) -------------------------------------------
int small_ring() {
    std::puts("\nS1  a ring too small for the whole image: publish() fails");
    uint8_t in[bus::MAX_MESSAGE];
    auto raw = core().create_subscriber("local://selftest/small");
    bus::StateWriter<Blob<4096>> writer("local://selftest/small", 5);
    bool all_failed = writer.ok();
    for (int i = 0; i < 20; ++i) {
        writer->bytes[i] = static_cast<uint8_t>(i + 1);          // a change of one byte: 28 bytes as a partial message
        all_failed = !writer.publish() && all_failed;
    }
    size_t reached = 0;
    while (raw->poll(in, sizeof in, false) > 0) ++reached;
    std::printf("    20 times publish(): %" PRIu64 " failures, %" PRIu64 " whole images and %" PRIu64 " partial updates sent; "
                "messages on the topic: %zu\n", writer.failures(), writer.fulls(), writer.partials(), reached);
    check(all_failed && writer.failures() == 20 && writer.fulls() == 0 && writer.partials() == 0 && reached == 0,
          "after a failed publish() the next one sends the whole image again (W4): no partial update reaches readers that "
          "never got the image");
    bus::StateWriter<DeviceState> small("local://selftest/small2", 5);
    bus::StateReader<DeviceState> reader("local://selftest/small2");
    bool ok = small.ok() && reader.ok();
    for (uint32_t i = 1; i <= 50; ++i) {
        fill(small.image(), i);
        ok = small.publish() && ok;
        const DeviceState* copy = reader.read();
        ok = ok && copy != nullptr && same(*copy, small.image());
    }
    check(ok && small.failures() == 0, "an image that fits works on the same small ring");
    std::printf("\nRESULT: %d checks, %d unexpected\n", g_checks, g_unexpected);
    return g_unexpected == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2 || std::getenv("MB_DDF_SHM_NAME") == nullptr) {
        std::fprintf(stderr, "usage: MB_DDF_SHM_NAME=/MB_DDF_SELFTEST_x topic_selftest CONFIG\n");
        return 2;
    }
    MB_DDF::Debug::Logger::instance().set_level(MB_DDF::Debug::LogLevel::FATAL);   // the tests provoke many warnings
    if (!core().initialize_from_file(argv[1])) return 3;
    if (argc > 2) {   // one part of a test with several processes
        const std::string role = argv[2];
        const int seconds = argc == 5 ? std::atoi(argv[4]) : 0;
        int rc = 2;
        if (argc == 3 && role == "small-ring") rc = small_ring();
        else if (seconds >= 1 && seconds <= 60 && role == "stress-writer") rc = stress_writer(argv[3], seconds);
        else if (seconds >= 1 && seconds <= 60 && role == "stress-reader") rc = stress_reader(argv[3], seconds);
        else if (seconds >= 1 && seconds <= 60 && role == "failover-reader") rc = failover_reader(argv[3], seconds);
        else if (argc == 6 && role == "paced-writer") rc = paced_writer(argv[3], std::min(60, std::max(1, std::atoi(argv[4]))), std::atoi(argv[5]));
        else std::fprintf(stderr, "usage: topic_selftest CONFIG [small-ring | stress-writer|stress-reader|failover-reader TOPIC SECONDS(1..60) | "
                                  "paced-writer TOPIC SECONDS SOURCE]\n");
        std::fflush(stdout);
        core().shutdown();
        return rc;
    }
    std::printf("mbddf_topic.h self-test; MB_DDF layout 0x%04x; header %zu bytes\n", MB_DDF::DDS::DDSCore::VERSION, sizeof(bus::Header));
    g1_bytes();
    g2_property();
    g3_reader_rules();
    g4_growth();
    g5_garbage();
    l1_roundtrip();
    l2_writer_behaviour();
    l3_late_and_lapped();
    l4_mismatch();
    l5_sizes();
    l6_events();
    l7_state_wait();
    l8_names();
    l9_several_writers();
    l10_nan();
    core().shutdown();
    std::printf("\nRESULT: %d checks, %d unexpected\n", g_checks, g_unexpected);
    return g_unexpected == 0 ? 0 : 1;
}
