"""alg.py: kernel crypto through AF_ALG against Python's hashlib, and every AES/ChaCha implementation against the generic one"""
import hashlib, hmac, os, random, re, socket, zlib
random.seed(1); drivers = {}
for block in open('/proc/crypto').read().split('\n\n'):
    f = dict(re.findall(r'^(\w[\w ]*?)\s*: (.*)$', block, re.M))
    if f.get('type') in ('shash', 'ahash', 'skcipher') and f.get('internal') == 'no': drivers.setdefault((f['type'].replace('ahash', 'shash'), f['name']), []).append(f['driver'])
def hashed(name, data, key=None):
    with socket.socket(socket.AF_ALG, socket.SOCK_SEQPACKET) as a:
        a.bind(('hash', name))
        if key is not None: a.setsockopt(socket.SOL_ALG, socket.ALG_SET_KEY, key)
        op, _ = a.accept()
        with op:
            cut = random.randrange(len(data) + 1); op.sendall(data[:cut], socket.MSG_MORE); op.sendall(data[cut:]); return op.recv(64)
def crypt(name, key, iv, data, enc):
    with socket.socket(socket.AF_ALG, socket.SOCK_SEQPACKET) as a:
        a.bind(('skcipher', name)); a.setsockopt(socket.SOL_ALG, socket.ALG_SET_KEY, key); op, _ = a.accept()
        with op: op.sendmsg_afalg([data], op=socket.ALG_OP_ENCRYPT if enc else socket.ALG_OP_DECRYPT, **({'iv': iv} if iv else {})); return op.recv(len(data))
sizes = [0, 1, 7, 15, 16, 17, 63, 64, 65, 127, 128, 129, 255, 1000, 4095, 4096, 4097, 20000] + [random.randrange(9000) for _ in range(40)]
datas = [os.urandom(n) for n in sizes]
for n in ('md5', 'sha1', 'sha224', 'sha256', 'sha384', 'sha512', 'sha3-256', 'sm3'):
    for d in drivers.get(('shash', n), [n]):
        try: bad = sum(hashed(d, x) != hashlib.new(n.replace('-', '_'), x).digest() for x in datas); print(f'  {n:<10} {d:<28} {len(datas)} messages, {bad} wrong')
        except (OSError, ValueError) as e: print(f'  {n:<10} {d:<28} not available: {e}')
for n, h in (('hmac(sha256)', 'sha256'), ('hmac(sha1)', 'sha1')):
    try: k = os.urandom(32); print(f'  {n}: {sum(hashed(n, x, k) != hmac.new(k, x, h).digest() for x in datas)} wrong')
    except OSError as e: print(f'  {n}: not available: {e}')
for d in drivers.get(('shash', 'crc32'), []): print(f'  crc32 {d}: {sum(int.from_bytes(hashed(d, x, bytes(4)), "little") != (zlib.crc32(x, 0xffffffff) ^ 0xffffffff) for x in datas)} wrong')
for n, keys, ivlen in (('ecb(aes)', (16, 24, 32), 0), ('cbc(aes)', (16, 24, 32), 16), ('ctr(aes)', (16, 24, 32), 16), ('xts(aes)', (32, 64), 16), ('chacha20', (32,), 16), ('xchacha20', (32,), 32), ('cts(cbc(aes))', (16, 32), 16)):
    refs = {}
    try: crypt(n, os.urandom(keys[0]), os.urandom(ivlen), bytes(64), True)
    except OSError as e: print(f'  {n}: not available: {e}'); continue
    cand = sorted(set(drivers.get(('skcipher', n), []) + [n])); cases = []
    for _ in range(60):
        size = random.randrange(16, 5000); size -= size % 16 if n[:3] in ('ecb', 'cbc') else 0; cases.append((os.urandom(random.choice(keys)), os.urandom(ivlen), os.urandom(size)))
    for d in cand:
        bad = 0; res = []
        for k, iv, x in cases:
            try: y = crypt(d, k, iv, x, True); bad += crypt(d, k, iv, y, False) != x; res.append(y)
            except OSError as e: res.append(str(e)); bad += 1
        refs[d] = res; print(f'  {n:<14} {d:<34} 60 cases, {bad} not decrypted, {sum(a != b for a, b in zip(res, refs[cand[0]]))} different from {cand[0]}')
