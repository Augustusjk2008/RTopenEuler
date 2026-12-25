# gw.sh: DomainGateway between two network namespaces that stand for two boards (run on the board image)
for n in n1 n2; do ip netns del $n 2>/dev/null; ip netns add $n; done
ip link add v1 netns n1 type veth peer name v2 netns n2
ip -n n1 addr add 10.9.0.1/24 dev v1; ip -n n2 addr add 10.9.0.2/24 dev v2
for x in "n1 v1" "n2 v2"; do set -- $x; ip -n $1 link set lo up; ip -n $1 link set $2 up; done
# two "boards": n1 runs the controller (domain 1); n2 runs a second copy as the other side (domain 2) under another name and segment
rm -rf /data/b2; mkdir -p /data/b2/lib; cp /data/app/rk1_app /data/b2/rk1_other; cp /data/app/lib/* /data/b2/lib/; rm -f /dev/shm/*
tx0=$(ip netns exec n1 cat /sys/class/net/v1/statistics/tx_packets); t0=$(date +%s)
cd /data/app; ip netns exec n1 ./rk1_app run 30 gateway 1 10.9.0.2 15000 > /tmp/a.log 2>&1 & a=$!
cd /data/b2; MB_DDF_SHM_NAME=/OTHER ip netns exec n2 ./rk1_other run 30 gateway 2 10.9.0.1 15000 > /tmp/b.log 2>&1 & b=$!
# wait until both sides are up (start-up is slow in an emulated board), then 3 s more
for i in $(seq 120); do grep -q 'running for' /tmp/a.log && grep -q 'running for' /tmp/b.log && break; sleep 0.5; done; sleep 3
echo "--- on the other side: set 33, sent only into its own segment"
MB_DDF_SHM_NAME=/OTHER ./rk1_other set 33
sleep 3
echo "--- topics of the other side"; MB_DDF_SHM_NAME=/OTHER ./rk1_other monitor 1 | head -8
# a stranger sends garbage to the UDP port: only the configured peer is accepted
ip -n n2 addr replace 10.9.0.77/24 dev v2; ip netns exec n2 python3 -c "
import socket
s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); s.bind(('10.9.0.77',15000))
for i in range(50): s.sendto(b'garbage',('10.9.0.1',15000))"
wait $a; echo "A exit $?"; wait $b; echo "B exit $?"
tx1=$(ip netns exec n1 cat /sys/class/net/v1/statistics/tx_packets); echo "--- UDP link n1 -> n2: $((tx1-tx0)) packets in $(( $(date +%s)-t0 )) s (both rt:// topics together are 2000 messages/s)"
echo "--- A"; grep -E "gateway|new target|rt-control  |WARN|ERROR" /tmp/a.log | grep -v "missed\|stale" | cut -c1-150
echo "--- B"; grep -E "gateway|new target|rt-control  |WARN|ERROR" /tmp/b.log | grep -v "missed\|stale" | cut -c1-150
ip netns del n1; ip netns del n2; rm -rf /data/b2 /dev/shm/OTHER /dev/shm/sem.OTHER_sem
