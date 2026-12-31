"""The two players' own records of each round have to agree."""
import sys
def read(p):
    out = {}
    for l in open(p):
        head, shots, taken, mine, theirs = l.strip().split('|')
        r, how, _, _ = head.split()
        out[int(r)] = (how, shots.split(), taken.split(), mine.split(), theirs.split())
    return out
a, b = read(sys.argv[1] + '/host/log'), read(sys.argv[1] + '/join/log')
assert a.keys() == b.keys() and a
for r in a:
    x, y = a[r], b[r]
    assert {x[0], y[0]} == {'won', 'lost'}, r
    assert [s.split(':')[0] for s in x[1]] == y[2] and [s.split(':')[0] for s in y[1]] == x[2], r
    assert x[3] == y[4] and y[3] == x[4], r
print(len(a), 'rounds agree on both Kindles')
