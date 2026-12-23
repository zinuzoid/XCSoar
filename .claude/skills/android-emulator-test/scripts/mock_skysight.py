#!/usr/bin/env python3
"""Fake Skysight server, so tests need no account and never touch the real one.

usage: mock_skysight.py start|stop|mode MODE|log|clear

MODE  ok        every request succeeds
      err500    regions, layers and data files answer 500 (any status works)
Login, last_updated and the file list always succeed, so that an error mode
reaches the downloads.  /status/CODE answers with that status and the body
"BODY<CODE>", /status/truncated breaks off early; both ignore the mode.
Serves https on port 443 with a throw-away certificate: XCSoar's curl setup
does not verify certificates.  Real credentials never belong in a test.
"""
import gzip, http.server, json, os, signal, ssl, struct, subprocess, sys, time
from urllib.parse import urlparse, parse_qs

work = os.path.join(os.environ.get('EMU_WORK', '/tmp/xcsoar-emulator'), 'mock')
os.makedirs(work, exist_ok=True)
P = lambda n: os.path.join(work, n)
LAYER = 'wstar_bsratio'

def make_nc(nlat=300, nlon=400, lat=(35.0, 60.0), lon=(-12.0, 30.0)):
    """A NetCDF classic file like Skysight's: diagonal bands of 2, 7 and 12
    (blue, green, red in our legend), two or three to a screen, with gaps."""
    name = lambda s: struct.pack('>i', len(s)) + s.encode() + b'\0' * (-len(s) % 4)
    attr = lambda n, t, raw: name(n) + struct.pack('>ii', t, 1) + raw + b'\0' * (-len(raw) % 4)
    none = struct.pack('>ii', 0, 0)
    atts = struct.pack('>ii', 0x0C, 3) + attr('_FillValue', 1, struct.pack('b', -127)) + \
        attr('add_offset', 5, struct.pack('>f', 0)) + attr('scale_factor', 5, struct.pack('>f', 0.1))
    axis = lambda r, n: struct.pack('>%df' % n, *(r[0] + (r[1] - r[0]) * i / (n - 1) for i in range(n)))
    body = bytes(20 + 50 * ((x + y) // 6 % 3) if (x + y) % 6 < 5 else 129   # 129 = -127, no data
                 for y in range(nlat) for x in range(nlon))
    body += b'\0' * (-len(body) % 4)
    def header(o):
        var = lambda n, dims, att, typ, size, off: name(n) + struct.pack('>i', len(dims)) + \
            b''.join(struct.pack('>i', d) for d in dims) + att + struct.pack('>iii', typ, size, off)
        return b'CDF\x01' + struct.pack('>i', 0) + struct.pack('>ii', 0x0A, 2) + \
            name('lat') + struct.pack('>i', nlat) + name('lon') + struct.pack('>i', nlon) + none + \
            struct.pack('>ii', 0x0B, 3) + var('lat', [0], none, 5, 4 * nlat, o) + \
            var('lon', [1], none, 5, 4 * nlon, o + 4 * nlat) + \
            var(LAYER, [0, 1], atts, 1, len(body), o + 4 * nlat + 4 * nlon)
    return header(len(header(0))) + axis(lat, nlat) + axis(lon, nlon) + body

class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def out(self, code, body, encoding=None, length=None):
        self.send_response(code)
        if encoding: self.send_header('Content-Encoding', encoding)
        if code == 302: self.send_header('Location', '/status/200')
        self.send_header('Content-Length', str(length or len(body)))
        self.end_headers(); self.wfile.write(body)
        with open(P('log'), 'a') as f: f.write(f'{code} {urlparse(self.path).path}\n')
    def j(self, o): self.out(200, json.dumps(o).encode())
    def do_POST(self):
        self.rfile.read(int(self.headers.get('Content-Length', 0))); self.do_GET()
    def do_GET(self):
        u = urlparse(self.path); p, q = u.path, parse_qs(u.query); now = int(time.time())
        if p == '/status/truncated':
            self.out(200, b'partial', length=100); self.close_connection = True; return
        if p.startswith('/status/'):
            c = int(p.split('/')[2]); return self.out(c, b'BODY%d' % c)
        if p.endswith('/auth'):
            return self.j({'key': 'dummy-key', 'valid_until': str(now + 1200), 'allowed_regions': ['EUROPE']})
        if p.endswith('/data/last_updated'): return self.j([{'layer_id': LAYER, 'time': str(now - 600)}])
        if p.endswith('/data'):
            t = int(q['from_time'][0])
            return self.j([{'time': str(t + 1800 * i), 'link': f'https://skysight.io/files/{t + 1800 * i}.nc.min'} for i in range(6)])
        mode = open(P('mode')).read().strip()
        if mode.startswith('err'): return self.out(int(mode[3:]), b'<html>server error</html>')
        if p.endswith('/regions'): return self.j([{'id': 'EUROPE', 'name': 'Europe'}])
        if p.endswith('/layers'):
            legend = ((0, (0, 0, 255)), (5, (0, 255, 0)), (10, (255, 0, 0)))
            return self.j([{'id': LAYER, 'name': 'B/S ratio', 'description': 'test layer', 'legend': {'colors': [
                {'value': str(v), 'color': [str(c) for c in rgb]} for v, rgb in legend]}}])
        if p.startswith('/files/'): return self.out(200, gzip.compress(open(P('data.nc'), 'rb').read(), 1), 'gzip')
        self.out(404, b'not found')
    def log_message(self, *a): pass

cmd = sys.argv[1] if len(sys.argv) > 1 else ''
if cmd == 'start':
    if not os.path.exists(P('cert.pem')):
        subprocess.run(['openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '30', '-subj', '/CN=skysight.io',
                        '-keyout', P('key.pem'), '-out', P('cert.pem')], check=True, capture_output=True)
    if not os.path.exists(P('data.nc')): open(P('data.nc'), 'wb').write(make_nc())   # or put your own file here
    open(P('mode'), 'w').write('ok'); open(P('log'), 'w').close()
    server = http.server.ThreadingHTTPServer(('127.0.0.1', 443), Handler)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(P('cert.pem'), P('key.pem'))
    server.socket = ctx.wrap_socket(server.socket, server_side=True)
    if os.fork(): print('fake Skysight server on port 443'); os._exit(0)
    os.setsid(); null = os.open(os.devnull, os.O_RDWR); [os.dup2(null, i) for i in range(3)]
    open(P('pid'), 'w').write(str(os.getpid())); server.serve_forever()
elif cmd == 'stop': os.kill(int(open(P('pid')).read()), signal.SIGTERM); os.unlink(P('pid'))
elif cmd == 'mode' and len(sys.argv) == 3: open(P('mode'), 'w').write(sys.argv[2])
elif cmd == 'log': print(open(P('log')).read(), end='')
elif cmd == 'clear': open(P('log'), 'w').close()
else: sys.exit(__doc__)
