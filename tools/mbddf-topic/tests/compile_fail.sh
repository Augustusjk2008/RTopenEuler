#!/bin/bash
# compile_fail.sh MBDDF_INCLUDE_DIR: types the library must refuse, each with the message it must give.
# One compiler at a time; -fsyntax-only, so nothing is written.
HERE=$(cd "$(dirname "$0")" && pwd); INC=$1; CXX=${CXX:-g++}
BAD=0
try() {  # NAME EXPECTED-MESSAGE CODE
  local out
  out=$(printf '#include "mbddf_topic.h"\n#include <string>\n%s\n' "$3" | $CXX -std=c++17 -fsyntax-only -I"$HERE/../include" -I"$INC" -x c++ - 2>&1)
  if [ $? -ne 0 ] && printf '%s' "$out" | grep -q -F "$2"; then
    echo "    [ok]         does not compile: $1"
  else
    echo "    [UNEXPECTED] $1: compiled, or failed without \"$2\""; BAD=1
  fi
}
# The same code with a type that is allowed must compile: the failures below come from the types alone.
printf '#include "mbddf_topic.h"\nstruct S { double x; }; bus::StateWriter<S>* w; bus::StateReader<S>* r; bus::MultiStateReader<S>* m;\nvoid f(bus::EventWriter& e, bus::Event& v) { S s{}; e.send(256, bus::Level::Info, s); v.get(s); }\n' |
  $CXX -std=c++17 -fsyntax-only -I"$HERE/../include" -I"$INC" -x c++ - 2>/dev/null && echo "    [ok]         compiles: a plain structure" || { echo "    [UNEXPECTED] a plain structure does not compile"; BAD=1; }
try "an image with a std::string" "可按字节复制" 'struct S { std::string name; }; bus::StateWriter<S>* w = new bus::StateWriter<S>("local://x", 1);'
try "an image of 4097 bytes" "不能超过 4096 字节" 'struct S { unsigned char b[4097]; }; bus::StateReader<S>* r = new bus::StateReader<S>("local://x");'
try "an image aligned to 16 bytes" "超过 8 字节的对齐" 'struct alignas(16) S { double x[2]; }; bus::StateReader<S>* r = new bus::StateReader<S>("local://x");'
try "an image with a std::string for MultiStateReader" "可按字节复制" 'struct S { std::string name; }; bus::MultiStateReader<S>* r = new bus::MultiStateReader<S>("local://x", {1, 2});'
try "SCHEMA = 0" "SCHEMA 的取值是 1 到 255" 'struct S { static constexpr unsigned char SCHEMA = 0; double x; }; bus::StateWriter<S>* w = new bus::StateWriter<S>("local://x", 1);'
try "bus::ImageHead that is not the first member" "必须是镜像的第一个成员" 'struct S { double x; bus::ImageHead head; }; void f(bus::StateWriter<S>& w) { w.publish(); }'
try "an event body with a std::string" "事件的消息体必须是可按字节复制" 'struct B { std::string s; }; void f(bus::EventWriter& w, const B& b) { w.send(256, bus::Level::Info, b); }'
try "an event body of 4097 bytes" "事件的消息体不能超过 4096 字节" 'struct B { unsigned char b[4097]; }; void f(bus::EventWriter& w, const B& b) { w.send(256, bus::Level::Info, b); }'
exit $BAD
