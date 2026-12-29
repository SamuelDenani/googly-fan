# How does this OS answer mDNS for its own name? One-shot query (ephemeral port) against a full one (port 5353).
import select, socket, struct, sys, time
G = ('224.0.0.251', 5353)
name = socket.gethostname().split('.')[0]
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.connect(('8.8.8.8', 53)); ip = s.getsockname()[0]; s.close()
print('host', name, 'ip', ip, sys.platform)
def query(txid):
    q = struct.pack('>6H', txid, 0, 1, 0, 0, 0)
    for l in (name, 'local'): q += bytes([len(l)]) + l.encode()
    return q + b'\0' + struct.pack('>2H', 1, 1)
def mk(port):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    if hasattr(socket, 'SO_REUSEPORT'): s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)
    s.bind(('', port))
    s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(ip))
    s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 255)
    s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_LOOP, 1)
    if port: s.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, socket.inet_aton(G[0]) + socket.inet_aton(ip))
    return s
full, shot = mk(5353), mk(0)
def listen(label, secs):
    end = time.time() + secs
    while time.time() < end:
        for r in select.select([full, shot], [], [], 0.2)[0]:
            d, a = r.recvfrom(4096)
            kind = 'RESPONSE' if d[2] & 0x80 else 'query'
            print(label, 'heard on', '5353' if r is full else 'ephemeral', 'from', a, kind, 'qd/an/ns/ar', struct.unpack('>4H', d[4:12]), d.hex() if kind == 'RESPONSE' else '')
for i in range(3):
    print('--- one-shot', i); shot.sendto(query(0x1234), G); listen('one-shot', 2)
for i in range(3):
    print('--- full', i); full.sendto(query(0), G); listen('full', 2)
