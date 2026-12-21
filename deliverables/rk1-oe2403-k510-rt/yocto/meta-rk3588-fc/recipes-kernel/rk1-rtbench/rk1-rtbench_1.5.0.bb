# Same ABI and Kbuild integration. V5 prepares 1.5.0 from sources-v5.lock.
require rk1-rtbench_1.3.0.bb
DEFAULT_PREFERENCE = "-1"
do_compile:prepend() {
    grep -Fxq '#define TOOL_VERSION "1.5.0"' ${S}/rtbench.cpp || bbfatal 'Expected RTBench 1.5.0'
}
