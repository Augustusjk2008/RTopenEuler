# Runs worse() of board_test.py on made-up measurements: how often it marks a line by chance, and what it notices.
# usage: python3 -B latency_rule.py tools/uav-health/tests/board_test.py. Each value is a middle and the scatter between rounds, in us.
import importlib.util, random, sys
spec = importlib.util.spec_from_file_location("board_test", sys.argv[1])
board_test = importlib.util.module_from_spec(spec); spec.loader.exec_module(board_test)
r, ROUNDS = random.Random(4), 6
P999 = [(8, .4), (14, .5), (22, 1.5), (28, 2), (30, 2.5), (36, 3), (40, 3), (60, 5)]
HIGHEST = [(20, 3), (30, 4), (45, 6), (60, 8), (60, 8), (70, 9), (75, 10), (90, 12)]
values = lambda middle, scatter, shift=0: [max(1, round(r.gauss(middle + shift, scatter))) for _ in range(ROUNDS)]
tests = [any(board_test.worse(values(m, s), values(m, s)) for m, s in P999 + HIGHEST for _ in board_test.PAIRS) for _ in range(3000)]
print(f"no difference: {sum(tests) / len(tests) * 100:.1f} % of the tests have a mark (3 tables of 8 lines, P99.9 and highest value)")
for shift in (2, 3, 5, 10):
    print(f"the service adds {shift:>2} us to P99.9, marked:", ", ".join(f"{m}+-{s}: {sum(board_test.worse(values(m, s), values(m, s, shift)) for _ in range(1000)) / 10:.0f} %" for m, s in P999))
