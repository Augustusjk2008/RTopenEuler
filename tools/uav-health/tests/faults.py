#!/usr/bin/env python3
"""Plants faults in the sources, one at a time, and checks that the tests notice every one of them.

usage: faults.py OUT [WORD ...]    OUT: a folder outside the source tree; WORD: only faults with it in their name

Each fault is a small change of one source file and names the test that has to notice it. That test must pass on the
unchanged sources first: a test that always fails would notice everything. JOBS=N compilers at a time (default 4); the
test programs run one after the other. About two minutes.
"""
import concurrent.futures
import os
import re
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FLAGS = ["-std=c++17", "-O1", "-fPIC", "-fvisibility=hidden", "-D_GNU_SOURCE", "-I" + HERE + "/include", "-I" + HERE + "/src",
         f'-DRK1_UAV_HEALTH_VERSION="{re.search(r"VERSION ([0-9.]+) LANGUAGES", open(HERE + "/CMakeLists.txt").read())[1]}"']
SERVICE = ["healthd", "monitor", "metrics", "config", "transport"]
LOGIC = ["logic_test", "monitor", "metrics", "config", "transport"]

# (name, source file, test, [(text, replacement), ...]); test: logic, client NAME or service NAME
FAULTS = [
    # ---- judging applications
    ("limit one heartbeat too low", "monitor", "logic",
     [("period * (app.info.allowed_missed_heartbeats + 1)", "period * app.info.allowed_missed_heartbeats")]),
    ("one heartbeat ends a hang", "monitor", "logic",
     [("HEARTBEAT, overdue, now, limit)", "HEARTBEAT, overdue, now, 0)")]),
    ("late beats clear a hang", "monitor", "logic", [("app.steady_ns >= app.beat_ns", "true")]),
    ("valid recovery continually reset", "monitor", "logic",
     [("(!recovering || overdue || resumed || caught_up) && begins(app, HEARTBEAT, overdue,",
       "begins(app, HEARTBEAT, overdue || (recovering && !resumed && !caught_up),")]),
    ("any change counts as healthy", "monitor", "logic", [("(span - 1) / limit > delta", "delta == 0")]),
    ("slow beats never accumulate", "monitor", "logic", [("advance(app.latest_ns, delta)", "after")]),
    ("old gap held against new beats", "monitor", "logic", [("too_few || resumed ? after", "too_few ? after")]),
    ("first beat after a gap is overdue", "monitor", "logic", [("too_few && !resumed", "too_few")]),
    ("beats have to make up for the gap", "monitor", "logic", [("resumed ? advance(looked_ns_, delta - 1) : ", "")]),
    ("recovery counted from catching up", "monitor", "logic", [("overdue || resumed || caught_up", "overdue || caught_up")]),
    ("beats that are always late end a hang", "monitor", "logic", [("advance(looked_ns_, delta - 1)", "after")]),
    ("late beats at every look end a hang", "monitor", "logic", [("overdue ? looked_ns_ : resumed", "overdue ? after : resumed")]),
    ("missing intermediate look", "healthd", "service sampling", [(" * 500000L;", " * 1000000L;")]),
    ("hang reported again and again", "monitor", "logic",
     [("    changing_ = false;\n    return wrong ?", "    active_ = false;\n    return wrong ?")]),
    ("late heartbeats count as missed", "monitor", "logic",
     [("(2 * silence - period) / (2 * period)", "2 * silence / (2 * period - period / 2)")]),
    ("missed heartbeats forgotten at the end", "monitor", "logic",
     [("missed_by_gone_apps_ += app.missed + app.missing;", "")]),
    ("missed heartbeats forgotten after a hang", "monitor", "logic", [("app.missed += app.missing;", "")]),
    ("longest silence is the last one", "monitor", "logic",
     [("app.longest_silence_ns = std::max(app.longest_silence_ns, silence);", "app.longest_silence_ns = silence;")]),
    ("start never judged", "monitor", "logic", [("!app.started && silence > startup", "false")]),
    ("start judged as a hang", "monitor", "logic", [("app.started && span > limit", "span > limit")]),
    ("registered again looks like a start", "monitor", "logic",
     [("    app.registered_ns = app.beat_ns", "    app.beats = load(block->heartbeats);\n    app.registered_ns = app.beat_ns")]),
    ("heartbeats dated too early", "monitor", "logic", [("        app.beat_ns = after;", "        app.beat_ns = before;")]),
    ("progress dated too early", "monitor", "logic", [("app.progress = app.seen.progress;\n        app.progress_ns = after;", "app.progress = app.seen.progress;\n        app.progress_ns = before;")]),
    ("held up while it judges", "monitor", "logic", [("    const uint64_t now = before;", "    const uint64_t now = after;")]),
    ("progress never judged", "monitor", "logic", [("unchanged > allowed", "false")]),
    ("progress judged during a hang", "monitor", "logic", [(" && !app.watch[HEARTBEAT].active()", "")]),
    ("progress judged unasked", "monitor", "logic", [("app.info.progress_timeout_ms != 0 && ", "")]),
    ("flickering state", "monitor", "logic", [("STATE_CLEAR_AFTER = SECOND", "STATE_CLEAR_AFTER = 0")]),
    ("invalid state accepted", "monitor", "logic",
     [("app.state >= RK1_HEALTH_APP_FAILED", "app.state == RK1_HEALTH_APP_FAILED")]),
    ("reported state ignored", "monitor", "logic", [("app.state == RK1_HEALTH_APP_DEGRADED, now", "false, now")]),
    ("fault bits ignored", "monitor", "logic", [("app.fault_bits != 0, now", "false, now")]),
    ("flickering bits fill the log", "monitor", "logic", [("app.reported_bits |= app.fault_bits;", "")]),
    ("fault bits not updated", "monitor", "logic", [("fault->detail = app.fault_bits;", "")]),
    ("only the first application watched", "monitor", "logic",
     [("            judge(app, before, after);\n", "            judge(app, before, after);\n            return;\n")]),
    ("crash taken for an orderly end", "monitor", "logic", [("    if (closed) {\n", "    if (true) {\n")]),
    ("orderly end taken for a crash", "monitor", "logic", [("    if (closed) {\n", "    if (false) {\n")]),
    ("faults outlive the application", "monitor", "logic", [("if (app.watch[watch].active()) {", "if (false) {")]),
    ("crash never over", "monitor", "logic", [("while (exited != nullptr && exited->active != 0)", "while (false)")]),
    ("only one of two crashes over", "monitor", "logic",
     [("    while (exited != nullptr && exited->active != 0)", "    if (exited != nullptr && exited->active != 0)")]),
    ("same names share one fault", "monitor", "logic", [("++fault->active;", "fault->active = 1;")]),
    ("faults without a limit", "monitor", "logic", [("}) >= RK1_HEALTH_MAX_FAULTS)", "}) >= 10000)")]),
    ("active faults pushed out", "monitor", "logic", [("fault.active == 0 && (place", "(place")]),
    ("full table loses a live fault", "monitor", "logic", [("if (place == nullptr) {", "if (place == nullptr) return &extra_exits_;\n        if (place == nullptr) {")]),
    ("overflow loses the last fault", "monitor", "logic", [("include(extra_exits_);", "")]),
    ("report not sorted", "monitor", "logic", [("a->last_ns > b->last_ns", "a->last_ns < b->last_ns")]),
    ("ended faults count", "monitor", "logic", [("        if (fault.active != 0) {\n            ++report", "        if (true) {\n            ++report")]),
    ("overall is the last fault", "monitor", "logic",
     [("std::max(report.overall, fault.severity", "std::max(0U * report.overall, fault.severity")]),
    ("end of a fault not recorded", "monitor", "logic", [("fault->ended_ns = now;", "")]),
    # ---- judging the board
    ("temperature limit missed", "monitor", "logic", [("state.temperature_millicelsius >= edge", "state.temperature_millicelsius > edge")]),
    ("one hot reading is enough", "monitor", "logic", [("TEMPERATURE_RAISE_AFTER = 2 * SECOND", "TEMPERATURE_RAISE_AFTER = 0")]),
    ("temperature hovers", "monitor", "logic", [("TEMPERATURE_MARGIN = 5000", "TEMPERATURE_MARGIN = 0")]),
    ("temperature limit 0 is a limit", "monitor", "logic", [("config_.temperature_limit_c != 0 && ", "")]),
    ("no time to mount or connect", "monitor", "logic", [("BOOT_GRACE = 30 * SECOND", "BOOT_GRACE = 0")]),
    ("late unmount gets new grace", "monitor", "logic", [("data_seen_ = data_seen_ || ", "data_seen_ = ")]),
    ("missing partition is also full", "monitor", "logic", [("state.data_state != RK1_HEALTH_DATA_NOT_MOUNTED && config_", "config_")]),
    ("free space hovers", "monitor", "logic", [("least + least / 10 : least", "least : least")]),
    ("short interruptions unnoticed", "monitor", "logic", [("seen.down_count != link.down_count;", "false;")]),
    ("old interruptions reported", "monitor", "logic", [("link.known && link.seen_up && ", "link.seen_up + 1 != 0 && ")]),
    ("link counts as back at once", "monitor", "logic", [("LINK_CLEAR_AFTER = 2 * SECOND", "LINK_CLEAR_AFTER = 0")]),
    # ---- readings and settings
    ("frost unnoticed", "metrics", "logic", [("value > -200000", "value > 0")]),
    ("not the hottest sensor", "metrics", "logic",
     [("std::max(state.temperature_millicelsius, static_cast<int32_t>(value))", "static_cast<int32_t>(value)"),
      ("read_temperature(SystemState &state) const {\n", "read_temperature(SystemState &state) const {\n    state.temperature_millicelsius = 1;\n")]),
    ("root file system taken for /data", "metrics", "logic", [("here.st_dev == above.st_dev && here.st_ino != above.st_ino", "false")]),
    ("read-only unnoticed", "metrics", "logic", [("(space.f_flag & ST_RDONLY) != 0", "false")]),
    ("load since the boot", "metrics", "logic", [("    cpu_total_ = all;\n    cpu_idle_ = unused;\n", "    cpu_total_ = 1;\n")]),
    ("free memory instead of available", "metrics", "logic", [("MemAvailable:", "MemFree:")]),
    ("switched off interface counts as up", "metrics", "logic", [('"/carrier", value) && value == 1', '"/carrier", value) != (value == 0)')]),
    ("settings out of range accepted", "config", "logic", [("number < least || number > most", "false")]),
    ("unknown settings unnoticed", "config", "logic",
     [("            problems.push_back(where + (known ?", "            if (known) problems.push_back(where + (known ?")]),
    ("files from Windows not understood", "config", "logic", [('" \\t\\r\\n"', '" \\t"')]),
    # ---- the client library
    ("system call in a real-time call", "client", "client real-time-calls",
     [("__atomic_fetch_add(&client->block->heartbeats", "getppid();\n    __atomic_fetch_add(&client->block->heartbeats")]),
    ("lock in a real-time call", "client", "client real-time-calls",
     [("    __atomic_store_n(&client->block->progress, progress, __ATOMIC_RELAXED);",
       "    static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;\n    pthread_mutex_lock(&m);\n"
       "    client->block->progress = progress;\n    pthread_mutex_unlock(&m);")]),
    ("allocation in a real-time call", "client", "client real-time-calls",
     [("    __atomic_store_n(&client->block->fault_bits", "    void *volatile p = malloc(32);\n    free(p);\n    __atomic_store_n(&client->block->fault_bits")]),
    ("heartbeats get lost", "client", "client shared-handle",
     [("__atomic_fetch_add(&client->block->heartbeats, 1U, __ATOMIC_RELAXED);",
       "__atomic_store_n(&client->block->heartbeats, __atomic_load_n(&client->block->heartbeats, __ATOMIC_RELAXED) + 1, __ATOMIC_RELAXED);")]),
    ("orderly end not marked", "client", "client registration", [("\n        __atomic_store_n(&client->block->closed, 1U, __ATOMIC_RELEASE);", "")]),
    ("marked after the connection ended", "client", "client close-order",
     [("\n        __atomic_store_n(&client->block->closed, 1U, __ATOMIC_RELEASE);\n", "\n"),
      ("    if (client->sock >= 0) {\n        close(client->sock);\n    }\n",
       "    if (client->sock >= 0) {\n        close(client->sock);\n    }\n    __atomic_store_n(&client->block->closed, 1U, __ATOMIC_RELEASE);\n")]),
    ("open waits for ever", "transport", "client full-queue", [("SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK", "SOCK_SEQPACKET | SOCK_CLOEXEC")]),
    ("signals prolong the wait", "transport", "client interrupted-open",
     [("left = now < end ? static_cast<int>((end - now + 999999U) / 1000000U) : 0;", "left = static_cast<int>(timeout_ms + 0 * static_cast<int64_t>(now + end));")]),
    ("signals end the wait", "transport", "client interrupted-open", [("        if (errno != EINTR) {\n", "        if (true) {\n")]),
    ("late answer not awaited", "client", "client silent-service",
     [("            disconnect(client);\n        }\n    }\n    return status;", "            disconnect(client);\n        }\n    } else {\n        disconnect(client);\n    }\n    return status;")]),
    ("never registers again", "client", "client restart",
     [("        disconnect(client);\n        set_status(client, answer);\n", "        disconnect(client);\n        set_status(client, answer);\n        return nullptr;\n")]),
    ("registers again only after a while", "client", "client restart", [("pause = 0;  ", "pause = 1500;  ")]),
    ("reason of a refusal not shown", "client", "client refused", [("        set_status(client, answer);\n        if", "        if")]),
    ("floods a failing service", "client", "client failing-service", [("pause = pause * 2 < FIRST_PAUSE_MS ? FIRST_PAUSE_MS : pause * 2 > LONGEST_PAUSE_MS ? LONGEST_PAUSE_MS : pause * 2;", "pause = FIRST_PAUSE_MS;")]),
    ("keeps asking after a refusal", "client", "client refused", [("pause = LONGEST_PAUSE_MS;   // refused", "// refused")]),
    ("service that starts later unnoticed", "client", "client no-service",
     [("status = start_helper(*client);", "status = client->status == 0 ? start_helper(*client) : 0;")]),
    ("helper failure looks registered", "client", "client helper-failure",
     [("status = start_helper(*client);", "start_helper(*client); status = 0;")]),
    ("helper bound to the caller's CPU", "client", "client helper-thread", [("    if (have_cpus) {\n        pthread_attr_setaffinity_np(&attributes, sizeof(cpus), &cpus);\n    }\n", "")]),
    ("helper with the caller's policy", "client", "client helper-thread", [("PTHREAD_EXPLICIT_SCHED", "PTHREAD_INHERIT_SCHED")]),
    ("helper takes signals", "client", "client helper-thread", [("    pthread_sigmask(SIG_SETMASK, &all, &before);", "    pthread_sigmask(SIG_SETMASK, nullptr, &before);")]),
    ("caller loses its signals", "client", "client helper-thread", [("    pthread_sigmask(SIG_SETMASK, &before, nullptr);\n", "")]),
    ("child unregisters its parent", "client", "client fork", [("client->owner == getpid()", "client->owner != 0")]),
    ("programs keep the connection", "transport", "client fork", [("SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK", "SOCK_SEQPACKET | SOCK_NONBLOCK")]),
    ("block not sealed", "transport", "client registration", [("F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL) == 0", "F_SEAL_SHRINK) == 0")]),
    ("block left behind", "client", "client nothing-left", [("        munmap(client->block, sizeof(rk1_health_block));\n", "")]),
    ("descriptor left behind", "client", "client nothing-left", [("        close(client->memfd);\n", "")]),
    ("version of the service unchecked", "client", "client wrong-answers", [(" || reply.header.version != RK1_HEALTH_PROTOCOL_VERSION", "")]),
    ("version of the report unchecked", "client", "client query", [("header.version != RK1_HEALTH_PROTOCOL_VERSION ||\n        header.type", "header.type")]),
    ("size of the structure ignored", "client", "client short-structure", [("given->structure_size < known ? given->structure_size : known", "known")]),
    ("options unchecked", "client", "client wrong-options", [("options.heartbeat_period_ms <= 60000", "true")]),
    ("path in the options ignored", "transport", "client environment", [("if (path != nullptr && path[0] != '\\0')", "if (false)")]),
    # ---- the service
    ("never looks by itself", "healthd", "service hang", [("now = look();\n    if (now >= next_system_)", "now = monotonic_ns();\n    if (now >= next_system_)")]),
    ("looks before it notices ends", "healthd", "service order", [("    notice_ends();\n    const uint64_t before", "    const uint64_t before")]),
    ("registers before it notices ends", "healthd", "service order", [("    notice_ends();\n    const int slot", "    const int slot")]),
    ("notices ends only when it looks", "healthd", "service order", [("                    end_registration(index);\n", "")]),
    ("event of an earlier registration", "healthd", "service order", [("registered_[index].fd >= 0 && registered_[index].serial == serial", "registered_[index].fd >= 0")]),
    ("busy with a connection that ended", "healthd", "service strange-connections", [("size == -EAGAIN) {", "size == -EAGAIN || size == 0) {")]),
    ("silent connections kept", "healthd", "service strange-connections", [("now - connection.since > WAITING_LIMIT", "false")]),
    ("stops listening", "healthd", "service strange-connections", [("    listen_again(true);\n", "")]),
    ("block that can shrink accepted", "transport", "service blocks", [("(seals & F_SEAL_SHRINK) == 0 || ", "")]),
    ("size of the block unchecked", "transport", "service blocks", [("info.st_size != static_cast<off_t>(sizeof(rk1_health_block))", "info.st_size < 0")]),
    ("content of the block unchecked", "transport", "service blocks", [("candidate->magic != RK1_HEALTH_MAGIC || ", "")]),
    ("foreign descriptors left open", "transport", "service blocks", [("            } else {\n                close(descriptor);\n            }", "            }")]),
    ("block descriptors left open", "healthd", "service blocks", [("        close(memfd);    ", "        // close(memfd);    ")]),
    ("listens to registered applications", "healthd", "service strange-connections", [("EPOLL_CTL_MOD, registration.fd, 0, tag", "EPOLL_CTL_MOD, registration.fd, EPOLLIN, tag")]),
    ("limits of a registration unchecked", "healthd", "service wrong-registrations", [("request.heartbeat_period_ms < 1 || ", "")]),
    ("mark of an orderly end ignored", "healthd", "service healthy", [("__atomic_load_n(&block->closed, __ATOMIC_ACQUIRE) != 0", "false")]),
    ("mark of an orderly end assumed", "healthd", "service crash", [("__atomic_load_n(&block->closed, __ATOMIC_ACQUIRE) != 0", "true")]),
    ("orderly end waits for the connection", "healthd", "service terminated", [("(peers[slot].fd >= 0 && registered_[slot].unregistered())", "false")]),
    ("own end reported as crashes", "healthd", "service restart",
     [("    // The applications notice the end of their connections and register",
       "    for (size_t i = 0; i < registered_.size(); ++i) {\n        if (registered_[i].fd >= 0) end_registration(i);\n    }\n    // The applications notice the end")]),
    ("second instance takes the socket", "healthd", "service two-instances", [("probe >= 0 || probe == -EAGAIN", "false"), ("probe == -ECONNREFUSED && ", "")]),
    ("removes a file that is no socket", "healthd", "service two-instances", [(" && S_ISSOCK(info.st_mode)", "")]),
    ("only its own user may connect", "healthd", "service two-instances", [("0666", "0600")]),
    ("socket of systemd ignored", "healthd", "service restart", [("std::atoi(pid) != getpid()", "true")]),
    ("removes the socket of systemd", "healthd", "service restart", [("    if (own) {\n        unlink", "    if (true) {\n        unlink")]),
    ("names not cleaned", "healthd", "service names", [("            target[at++] = '?';", "            target[at] = source[at];\n            ++at;")]),
    ("process id not taken from the kernel", "healthd", "service healthy", [("info.pid = peer.pid;", "info.pid = 1;")]),
    ("settings ignored", "healthd", "service board", [("        load_config(config_path, config, problems);\n    }\n    for", "    }\n    for")]),
    ("board never read", "healthd", "service board", [("        monitor_.system(reader_.read(), now);\n", "")]),
    ("other version gets no answer", "healthd", "service strange-connections", [("            answer(waiting.fd, -EPROTO, 0);\n", "")]),
    ("SIGTERM kills", "healthd", "service restart", [("    sigaction(SIGTERM, &action, nullptr);\n", "")]),
    ("journal assumed", "healthd", "service journal", [("info.st_dev == device && info.st_ino == inode", "true")]),
    # ---- rk1-healthctl
    ("always says healthy", "healthctl", "service crash", [("return static_cast<int>(report.head.overall);", "return 0;")]),
    ("waits for ever", "healthctl", "service held-up", [("QUERY_TIMEOUT_MS = 2000", "QUERY_TIMEOUT_MS = 60000")]),
    ("quotes break the JSON", "healthctl", "service names", [("text[i] == '\"' || text[i] == '\\\\'", "false")]),
    ("missing service looks healthy", "healthctl", "service output", [("return EXIT_UNAVAILABLE;", "return 0;")]),
    ("wrong plan accepted", "healthctl", "service output", [("(last && start <= text.size())", "false")]),
]


def compile_source(folder, name, source):
    extra = ["-fno-exceptions", "-fno-rtti"] if name in ("client", "transport") else []
    done = subprocess.run(["g++", *FLAGS, *extra, "-c", source, "-o", f"{folder}/{name}.o"], capture_output=True, text=True)
    if done.returncode != 0:
        sys.exit(f"{source} does not compile:\n{done.stderr[:3000]}")


def link(folder, objects, part):
    """Links what the test needs into folder/bin. objects: file name of each object"""
    def run(*command):
        subprocess.run(["g++", *command, "-pthread", "-ldl"], check=True)
    files = {name: objects.get(name, f"{OUT}/good/{name}.o") for name in SOURCES}
    binaries = f"{folder}/bin"
    os.makedirs(binaries)
    if part == "logic":
        run(*(files[name] for name in LOGIC), "-o", f"{binaries}/health_logic_test")
        return
    run("-shared", "-Wl,-soname,libRK1_UAV_Health.so.0.2", files["client"], files["transport"], "-o", f"{binaries}/libRK1_UAV_Health.so.0.2")
    os.symlink("libRK1_UAV_Health.so.0.2", f"{binaries}/libRK1_UAV_Health.so")
    library = [f"-L{binaries}", "-lRK1_UAV_Health"]
    if part == "client":   # the test's own copy of transport.cpp is always the good one
        run("-rdynamic", files["client_test"], f"{OUT}/good/transport.o", "-o", f"{binaries}/health_client_test", *library)
    else:
        run(*(files[name] for name in SERVICE), "-o", f"{binaries}/rk1-uav-healthd")
        run(files["healthctl"], "-o", f"{binaries}/rk1-healthctl", *library)


def passes(folder, test):
    """True, False, or None when the test did not come to an end"""
    part, _, name = test.partition(" ")
    binaries = f"{folder}/bin"
    command = {"logic": [f"{binaries}/health_logic_test"], "client": [f"{binaries}/health_client_test", name],
               "service": [sys.executable, f"{HERE}/tests/service_test.py", binaries, name]}[part]
    with open(f"{folder}/{test.replace(' ', '-')}.txt", "w") as output:
        process = subprocess.Popen(command, env={**os.environ, "LD_LIBRARY_PATH": binaries}, stdout=output,
                                   stderr=subprocess.STDOUT, start_new_session=True)
        try:
            return process.wait(40) == 0
        except subprocess.TimeoutExpired:
            return None
        finally:
            try:
                os.killpg(process.pid, 9)   # services and applications that a broken test leaves behind
            except ProcessLookupError:
                pass


def prepare(number, fault):
    name, source, test, changes = fault
    folder = f"{OUT}/{number:03}"
    os.makedirs(folder)
    text = open(f"{HERE}/src/{source}.cpp").read()
    for old, new in changes:
        if text.count(old) != 1:
            sys.exit(f"faults.py: the fault \"{name}\" does not fit {source}.cpp any more ({text.count(old)} places): {old!r}")
        text = text.replace(old, new)
    with open(f"{folder}/{source}.cpp", "w") as file:
        file.write(text)
    compile_source(folder, source, f"{folder}/{source}.cpp")
    link(folder, {source: f"{folder}/{source}.o"}, test.split()[0])
    return folder


def main():
    start = time.monotonic()
    chosen = [fault for fault in FAULTS if not sys.argv[2:] or any(word in fault[0] for word in sys.argv[2:])]
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(f"{OUT}/good")
    unnoticed = []
    with concurrent.futures.ThreadPoolExecutor(int(os.environ.get("JOBS", "4"))) as pool:
        paths = {name: f"{HERE}/{'tests' if name.endswith('_test') else 'src'}/{name}.cpp" for name in SOURCES}
        list(pool.map(lambda name: compile_source(f"{OUT}/good", name, paths[name]), SOURCES))
        broken = [pool.submit(prepare, number, fault) for number, fault in enumerate(chosen, 1)]
        for part in sorted({fault[2].split()[0] for fault in chosen}):
            link(f"{OUT}/good/{part}", {}, part)
        for test in sorted({fault[2] for fault in chosen}):
            if not passes(f"{OUT}/good/{test.split()[0]}", test):
                sys.exit(f"faults.py: the test \"{test}\" fails on the unchanged sources; see {OUT}/good")
        print(f"unchanged sources: all {len({fault[2] for fault in chosen})} tests that are used pass", flush=True)
        for (name, source, test, _), ready in zip(chosen, broken):
            result = passes(ready.result(), test)
            if result:
                unnoticed.append(name)
            print(f"{'NOT NOTICED' if result else 'noticed' if result is False else 'noticed (hangs)':15} {name}  [{source}.cpp, {test}]",
                  flush=True)
    print(f"{len(chosen) - len(unnoticed)} of {len(chosen)} faults noticed ({time.monotonic() - start:.0f} s)")
    return 1 if unnoticed else 0


SOURCES = ["healthd", "monitor", "metrics", "config", "transport", "client", "healthctl", "logic_test", "client_test"]

if __name__ == "__main__":
    if len(sys.argv) < 2 or sys.argv[1].startswith("-"):
        sys.exit(__doc__)
    OUT = os.path.realpath(sys.argv[1])
    if OUT == "/" or (OUT + "/").startswith(HERE + "/") or (HERE + "/").startswith(OUT + "/"):
        sys.exit("faults.py: OUT must be a folder of its own outside the source tree")
    if os.path.isdir(OUT) and os.listdir(OUT) and not os.path.isdir(f"{OUT}/good"):
        sys.exit(f"faults.py: {OUT} is not empty and not from faults.py")
    sys.exit(main())
