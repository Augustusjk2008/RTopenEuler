// An independent, deliberately plain implementation of the state messages of docs/mbddf-topic-framework.md
// (chapters 2 and 3), used only to check the library: a writer that sends exactly the ranges it is told to, and a
// reader that follows the table of 3.4. It shares the definitions of the header and of the range with the library
// (they are the document's), nothing else.
#pragma once

#include "mbddf_topic.h"

#include <cstring>
#include <vector>

namespace check {

class Writer {
public:
    Writer(uint8_t source, uint8_t schema, size_t total) : image(total, 0), source_(source), schema_(schema) {}

    std::vector<uint8_t> image;
    uint32_t seq = 0;

    std::vector<uint8_t> full() {
        std::vector<uint8_t> out(sizeof(bus::Header) + image.size());
        header(out, bus::FLAG_FULL, 0);
        std::memcpy(out.data() + sizeof(bus::Header), image.data(), image.size());
        return out;
    }

    /// The given ranges, in the given order; none = "no change". No check at all: the caller decides what is sent.
    std::vector<uint8_t> partial(const std::vector<bus::Range>& ranges) {
        size_t size = sizeof(bus::Header);
        for (const auto& r : ranges) size += sizeof r + r.len;
        std::vector<uint8_t> out(size);
        header(out, 0, static_cast<uint16_t>(ranges.size()));
        size_t pos = sizeof(bus::Header);
        for (const auto& r : ranges) {
            std::memcpy(out.data() + pos, &r, sizeof r);
            std::memcpy(out.data() + pos + sizeof r, image.data() + r.offset, r.len);
            pos += sizeof r + r.len;
        }
        return out;
    }

private:
    void header(std::vector<uint8_t>& out, uint8_t flags, uint16_t count) {
        const bus::Header h{bus::MAGIC, bus::VERSION, bus::KIND_STATE, flags, source_, 0, schema_, seq++,
                            static_cast<uint16_t>(image.size()), count};
        std::memcpy(out.data(), &h, sizeof h);
    }

    uint8_t source_, schema_;
};

class Reader {
public:
    Reader(uint8_t schema, size_t size) : image(size, 0), schema_(schema) {}

    std::vector<uint8_t> image;
    unsigned long long fulls = 0, partials = 0, rejected = 0, without_full = 0, gaps = 0;

    bool valid() const { return valid_; }

    /// True when the message was taken. Any message that is not taken makes the copy invalid.
    bool on_message(const void* data, size_t size) {
        const bool taken = take(static_cast<const uint8_t*>(data), size);
        if (!taken) valid_ = false;
        return taken;
    }

private:
    struct Piece {
        size_t offset, len;
        const uint8_t* data;
    };

    bool take(const uint8_t* bytes, size_t size) {
        bus::Header h;
        if (size < sizeof h) return ++rejected, false;
        std::memcpy(&h, bytes, sizeof h);
        const size_t total = h.a;
        if (h.magic != 0x424D || h.version != 1 || h.kind != 1) return ++rejected, false;       // 2.4, items 2 and 3
        if ((h.flags & 0xFE) != 0) return ++rejected, false;                                    // 2.4, item 4
        if (h.schema != schema_ || total < image.size() || total > 4096) return ++rejected, false;
        if (size > 16 + total) return ++rejected, false;
        if (h.flags & 1) {                                                                        // whole image
            if (h.b != 0 || size != 16 + total) return ++rejected, false;
            std::memcpy(image.data(), bytes + 16, image.size());
            valid_ = true;
            source_ = h.source;
            expect_ = h.seq + 1;
            return ++fulls, true;
        }
        std::vector<Piece> pieces;                                                                // 3.2, rules 1 and 2
        size_t pos = 16;
        for (unsigned i = 0; i < h.b; ++i) {
            if (size - pos < 4) return ++rejected, false;
            const size_t offset = bytes[pos] | (bytes[pos + 1] << 8), len = bytes[pos + 2] | (bytes[pos + 3] << 8);
            pos += 4;
            if (len == 0 || offset + len > total || len > size - pos) return ++rejected, false;
            pieces.push_back({offset, len, bytes + pos});
            pos += len;
        }
        if (pos != size) return ++rejected, false;
        if (!valid_) return ++without_full, false;
        if (h.source != source_ || h.seq != expect_) return ++gaps, false;
        for (const auto& p : pieces) {
            for (size_t i = 0; i < p.len && p.offset + i < image.size(); ++i) image[p.offset + i] = p.data[i];   // 3.7
        }
        expect_ = h.seq + 1;
        return ++partials, true;
    }

    uint8_t schema_;
    uint8_t source_ = 0;
    uint32_t expect_ = 0;
    bool valid_ = false;
};

/// What rule of 3.2 a state message of the library breaks, or nullptr. `image_size` is the writer's image size.
inline const char* writer_rule_broken(const uint8_t* bytes, size_t size, size_t image_size) {
    bus::Header h;
    if (size < sizeof h) return "shorter than a header";
    std::memcpy(&h, bytes, sizeof h);
    if (h.magic != bus::MAGIC || h.version != bus::VERSION || h.kind != bus::KIND_STATE || h.reserved != 0) return "header";
    if (h.a != image_size) return "total";
    if (h.flags == bus::FLAG_FULL) return (h.b == 0 && size == 16 + image_size) ? nullptr : "whole image";
    if (h.flags != 0) return "flags";
    if (h.b == 0) return size == 16 ? nullptr : "no change";
    if (size >= 16 + image_size) return "not shorter than a whole image";                         // rule 3
    size_t pos = 16, previous_end = 0;
    for (unsigned i = 0; i < h.b; ++i) {
        bus::Range r;
        if (size - pos < sizeof r) return "range head cut";
        std::memcpy(&r, bytes + pos, sizeof r);
        pos += sizeof r;
        if (r.len == 0 || size_t{r.offset} + r.len > image_size || r.len > size - pos) return "range";   // rule 1
        if (i != 0 && r.offset <= previous_end) return "ranges not ascending, or adjacent ranges not merged";   // rule 4
        if (r.offset % 8 != 0) return "range does not start on an 8-byte boundary";                // rule 5
        if ((r.offset + r.len) % 8 != 0 && size_t{r.offset} + r.len != image_size) return "range does not end on an 8-byte boundary";
        previous_end = r.offset + r.len;
        pos += r.len;
    }
    return pos == size ? nullptr : "bytes after the last range";                                   // rule 2
}

}  // namespace check
