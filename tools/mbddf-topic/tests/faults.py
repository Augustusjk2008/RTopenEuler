#!/usr/bin/env python3
"""faults.py HEADER            lists the names of the deliberate faults
faults.py HEADER NAME OUT   writes HEADER with that one fault to OUT

Each fault is one small wrong change of mbddf_topic.h that the self-test must notice (faults.sh runs them one by
one). A fault is (name, text in the header, replacement[, which occurrence]); the text must be found in the header,
otherwise the list is out of date and the script stops.
"""
import sys

FAULTS = [
    # ---- reader of a state topic
    ("reader-no-counter-check", "if (header.source != state.source || header.seq != state.expect) {", "if (header.source != state.source) {"),
    ("reader-no-writer-check", "if (header.source != state.source || header.seq != state.expect) {", "if (header.seq != state.expect) {"),
    ("reader-stays-valid", "        state.valid = false;\n        return why;", "        return why;"),
    ("reader-writes-past-copy", "if (image != nullptr && range.offset < image_size) {\n            std::memcpy(image + range.offset, bytes + pos, std::min<size_t>(range.len, image_size - range.offset));",
     "if (image != nullptr) {\n            std::memcpy(image + range.offset, bytes + pos, range.len);"),
    ("reader-range-past-end", "if (range.len == 0 || size_t{range.offset} + range.len > total || range.len > size - pos) {", "if (range.len == 0 || range.len > size - pos) {"),
    ("reader-whole-image-length", "if (header.b != 0 || size != sizeof header + total) {", "if (header.b != 0) {"),
    ("reader-whole-image-count", "if (header.b != 0 || size != sizeof header + total) {", "if (size != sizeof header + total) {"),
    ("reader-short-total", "header.schema != schema || total < image_size || total > MAX_BODY ||", "header.schema != schema || total > MAX_BODY ||"),
    ("reader-trailing-bytes", "    return pos == size;", "    return true;"),
    ("reader-applies-while-checking", "if (!walk_ranges(bytes, size, header.b, total, nullptr, 0)) {", "if (!walk_ranges(bytes, size, header.b, total, image, image_size)) {"),
    ("reader-unknown-flags", "(header.flags & ~FLAG_FULL) != 0 || header.schema != schema", "header.schema != schema"),
    ("reader-no-schema-check", "header.schema != schema || total < image_size", "total < image_size"),
    ("reader-ignores-range-count", "    for (size_t i = 0; i < count; ++i) {\n        Range range;", "    for (size_t i = 0; pos < size || i < count * 0; ++i) {\n        Range range;"),
    ("reader-16-bit-counter", "    walk_ranges(bytes, size, header.b, total, image, image_size);\n    state.expect = header.seq + 1;",
     "    walk_ranges(bytes, size, header.b, total, image, image_size);\n    state.expect = static_cast<uint16_t>(header.seq + 1);"),
    ("readers-take-newest-only", "subscriber.poll(message, MAX_MESSAGE, false);", "subscriber.poll(message, MAX_MESSAGE, true);"),
    ("readers-stop-too-early", "    for (int i = 0; i < 16; ++i) {\n        const uint64_t skipped", "    for (int i = 0; i < 1; ++i) {\n        const uint64_t skipped"),
    ("reader-skips-kept-messages", "subscriber_ = detail::open_reader(topic_, true);   // 先读", "subscriber_ = detail::open_reader(topic_, false);   // 先读"),
    ("reader-source-change-not-seen", "if (had_image && copy_.state.source != before) {", "if (had_image && copy_.state.source != before && false) {"),
    ("reader-restart-is-a-change", "if (had_image && copy_.state.source != before) {", "if (had_image && (copy_.state.source != before || copy_.state.expect == 1)) {"),
    # ---- reader of a state topic with several writers
    ("several-one-copy-for-all", "        Slot* slot = find(header.source);", "        Slot* slot = find(header.source) == nullptr ? nullptr : &slots_[0];"),
    ("several-unlisted-accepted", "        Slot* slot = find(header.source);", "        Slot* slot = find(header.source) == nullptr ? &slots_[0] : find(header.source);"),
    ("several-unlisted-invalidates", "            if (others_++ == 0) {", "            slots_[0].copy.state.valid = false;\n            if (others_++ == 0) {"),
    ("several-no-limit", "return slot->copy.state.valid && silence(*slot) <= max_silent_ms ?", "return slot->copy.state.valid ?"),
    ("several-valid-not-checked", "return slot->copy.state.valid && silence(*slot) <= max_silent_ms ?", "return silence(*slot) <= max_silent_ms ?"),
    ("several-kept-messages-are-life", "            if (emptied_) {\n", "            {\n"),
    ("several-counts-from-now", "slot->heard_at = emptied_at_;", "slot->heard_at = detail::Clock::now();"),
    ("several-unknown-sender-ignored", "                slot.copy.state.valid = false;\n", ""),
    ("several-wait-does-not-block", "        if (!ok() || std::any_of(", "        if (true || std::any_of("),
    ("several-wait-always-blocks", "        if (!ok() || std::any_of(slots_.begin(), slots_.end(), [](const Slot& slot) { return slot.changed; })) {", "        if (!ok()) {"),
    ("several-changed-stays", "            slot.changed = false;\n", ""),
    ("several-same-source-twice", "|| find(sources[i]) != nullptr) {", ") {"),
    ("several-source-255", "sources[i] > 254 ||", "sources[i] > 255 ||"),
    ("several-empty-list", "        if (slots_.empty()) {", "        if (false) {"),
    # ---- writer of a state topic
    ("writer-no-interval-by-count", "(options_.full_every_messages != 0 && state_.since_full + 1 >= options_.full_every_messages) ||", ""),
    ("writer-no-interval-by-time", "(options_.full_every_ms != 0 && detail::ms_since(last_full_) >= options_.full_every_ms);", "false;"),
    ("writer-partial-not-shorter", "if (pos + sizeof range + range.len >= limit) {", "if (pos + sizeof range + range.len > limit) {"),
    ("writer-partial-after-failure", "        state_.full_requested = true;   // 这一条没有发出去，读取者会看到计数不连续：下一条直接发全量\n", ""),
    ("writer-first-not-whole", "bool full_requested = true;   ///< 下一条必须是全量", "bool full_requested = false;   ///< 下一条必须是全量"),
    ("writer-compares-as-numbers", "        const bool changed = std::memcmp(image, sent_, sizeof(Image)) != 0;",
     "        const bool changed = [&] { for (size_t i = 0; i + 8 <= sizeof(Image); i += 8) { double a, b; std::memcpy(&a, image + i, 8); std::memcpy(&b, sent_ + i, 8); if (a != b) return true; } return std::memcmp(image, sent_, sizeof(Image)) != 0; }();"),
    ("writer-cycle-always", "        if (changed) {\n            bump_cycle(image_);\n        }", "        bump_cycle(image_);"),
    ("writer-cycle-never", "        if (changed) {\n            bump_cycle(image_);\n        }", ""),
    ("writer-ignores-full-only", "bool full = state_.full_requested || !options_.partial ||", "bool full = state_.full_requested ||"),
    # ---- events
    ("events-start-swapped", "detail::open_reader(topic_, start == EventStart::History);", "detail::open_reader(topic_, start != EventStart::History);"),
    ("events-restart-counted-as-loss", "event.lost_before = jump > 0 ? static_cast<uint32_t>(jump) : 0;", "event.lost_before = sender.seen ? header.seq - sender.expect : 0;"),
    ("events-text-characters", "good = c >= 0x20 && c <= 0x7E;", "good = true;"),
    ("events-text-length", "good = body <= MAX_TEXT;", "good = true;"),
    ("events-level", "header.b >= 1 && header.b <= 4;", "true;"),
    ("events-number", "if (((flags & FLAG_TEXT) == 0 && number < 256) || rank < 1 || rank > 4) {", "if (rank < 1 || rank > 4) {"),
    ("events-text-not-cleaned", "clean[i] = (line[i] >= 0x20 && line[i] <= 0x7E) ? line[i] : '?';", "clean[i] = line[i];"),
    ("events-short-body", "if (is_text || size < sizeof(Body)) {", "if (is_text) {"),
    # ---- common
    ("names-upper-case", "(c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';", "(c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';"),
    ("source-255", "if (source > 254) {", "if (source > 255) {"),
    ("wait-in-microseconds", "timeout_ms > 4294967U ? 4294967000U : timeout_ms * 1000U", "timeout_ms > 4294967U ? 4294967000U : timeout_ms * 1U"),
]


def main():
    header = open(sys.argv[1], encoding="utf-8").read()
    table = {fault[0]: fault for fault in FAULTS}
    if len(table) != len(FAULTS):
        sys.exit("two faults have the same name")
    if len(sys.argv) == 2:
        print("\n".join(fault[0] for fault in FAULTS))
        return 0
    fault = table.get(sys.argv[2])
    if fault is None:
        sys.exit(f"no fault named {sys.argv[2]}")
    old, new = fault[1], fault[2]
    which = fault[3] if len(fault) > 3 else None
    count = header.count(old)
    if count == 0 or (which is None and count != 1) or (which is not None and which >= count):
        sys.exit(f"{fault[0]}: the text to change is in the header {count} times; update faults.py")
    if which is None:
        changed = header.replace(old, new)
    else:
        parts = header.split(old)
        changed = old.join(parts[:which + 1]) + new + old.join(parts[which + 1:])
    open(sys.argv[3], "w", encoding="utf-8").write(changed)
    return 0


sys.exit(main())
