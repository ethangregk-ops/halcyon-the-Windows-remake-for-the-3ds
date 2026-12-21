#!/usr/bin/env python3
"""Tests Halcyon's DNS/TCP/HTTP code against the Linux kernel's TCP stack over a
TUN interface, with Python's http.server and a scapy-built DNS responder."""
import hashlib, http.server, os, socket, socketserver, subprocess, sys, tempfile, threading, time
from scapy.all import DNS, DNSRR
exe = sys.argv[1]
def sh(c): subprocess.run(c, shell=True, check=False, capture_output=True)
sh("ip link del htun0"); sh("ip tuntap add dev htun0 mode tun"); sh("ip addr add 10.9.0.1/24 dev htun0"); sh("ip link set htun0 up")
root = tempfile.mkdtemp(); __import__("atexit").register(__import__("shutil").rmtree, root, True)
page = b"<html><head><title>Halcyon test</title></head><body><h1>Hello, 3DS</h1><p>Plain HTTP over Halcyon's own TCP.</p></body></html>\n"
big = os.urandom(50 * 1024) + b"compressible text " * 6000
open(os.path.join(root, "page.html"), "wb").write(page); open(os.path.join(root, "big.bin"), "wb").write(big)
conns = set()
class H(http.server.SimpleHTTPRequestHandler):
    protocol_version = "HTTP/1.1"                 # keep-alive
    def __init__(s, *a, **k): super().__init__(*a, directory=root, **k)
    def setup(s): super().setup(); conns.add(s.client_address)
    def reply(s, body, extra=()):
        s.send_response(200); s.send_header("Content-Type", "text/plain"); s.send_header("Content-Length", str(len(body)))
        for k, v in extra: s.send_header(k, v)
        s.end_headers(); s.wfile.write(body)
    def do_POST(s):
        n = int(s.headers.get("Content-Length", 0)); data = s.rfile.read(n)
        s.reply(b"posted:" + data + b" type:" + s.headers.get("Content-Type", "").encode())
    def log_message(s, *a): pass
    def do_GET(s):
        if s.path == "/login": return s.reply(b"welcome", [("Set-Cookie", "session=abc123; Path=/; HttpOnly"), ("Set-Cookie", "theme=dark"), ("Set-Cookie", "other=x; Domain=elsewhere.example")])
        if s.path == "/expiry": return s.reply(b"ok", [("Set-Cookie", "old=1; Expires=Wed, 21 Oct 2015 07:28:00 GMT"), ("Set-Cookie", "keep=2; Max-Age=3600"), ("Set-Cookie", "later=3; Expires=Fri, 01 Jan 2049 00:00:00 GMT")])
        if s.path == "/logout": return s.reply(b"bye", [("Set-Cookie", "session=; Max-Age=0; Path=/")])
        if s.path.startswith("/echo"): return s.reply(b"cookie:" + s.headers.get("Cookie", "").encode())
        if s.path not in ("/gz", "/chunk", "/gzchunk"): return super().do_GET()
        import gzip
        body = gzip.compress(big) if "gz" in s.path else big
        s.send_response(200); s.send_header("Content-Type", "application/octet-stream")
        if "gz" in s.path: s.send_header("Content-Encoding", "gzip")
        if "chunk" in s.path:
            s.send_header("Transfer-Encoding", "chunked"); s.end_headers()
            for k in range(0, len(body), 7001): c = body[k:k + 7001]; s.wfile.write(b"%x;ext=1\r\n" % len(c) + c + b"\r\n")
            s.wfile.write(b"0\r\nX-Trailer: y\r\n\r\n")
        else:
            s.send_header("Content-Length", str(len(body))); s.end_headers(); s.wfile.write(body)
class P(http.server.BaseHTTPRequestHandler):          # a tiny HTTP proxy: answers "GET http://site/path"
    protocol_version = "HTTP/1.1"
    def log_message(s, *a): pass
    def do_GET(s):
        body = f"proxied {s.server.server_address[1]} {s.path} host={s.headers.get('Host')}".encode()
        if "lfonly" in s.path:                       # an older-style server: headers end with a bare "\n\n"
            page = b"<html><title>LF</title><body>Old server page</body></html>"
            s.wfile.write(b"HTTP/1.0 200 OK\nContent-Type: text/html\nContent-Length: %d\n\n" % len(page) + page); s.close_connection = True; return
        if "http09" in s.path:                       # no status line or headers at all
            s.wfile.write(b"<html>HTTP 0.9 style page</html>"); s.close_connection = True; return
        if "empty11" in s.path and s.request_version == "HTTP/1.1": body = b""          # a proxy that only answers old-style requests
        if "empty11" in s.path: s.protocol_version = s.request_version
        s.send_response(200); s.send_header("Content-Length", str(len(body))); s.end_headers(); s.wfile.write(body)
socketserver.ThreadingTCPServer.allow_reuse_address = True
srv = socketserver.ThreadingTCPServer(("10.9.0.1", 18080), H); srv.daemon_threads = True
for pp in (18091, 18092):
    ps = socketserver.ThreadingTCPServer(("10.9.0.1", pp), P); ps.daemon_threads = True; threading.Thread(target=ps.serve_forever, daemon=True).start()
threading.Thread(target=srv.serve_forever, daemon=True).start()
def dns_server():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("10.9.0.1", 53))
    while True:
        data, addr = s.recvfrom(600); q = DNS(data); name = q.qd.qname.decode()
        if name == "test.halcyon.":
            r = DNS(id=q.id, qr=1, rd=1, ra=1, qd=q.qd, an=[DNSRR(rrname="test.halcyon.", type="CNAME", rdata="www.test.halcyon."), DNSRR(rrname="www.test.halcyon.", type="A", rdata="10.9.0.1", ttl=60)])
        else:
            r = DNS(id=q.id, qr=1, rd=1, ra=1, rcode=3, qd=q.qd)
        s.sendto(bytes(r), addr)
threading.Thread(target=dns_server, daemon=True).start()
time.sleep(0.5)
def run(*args, env=None):
    e = dict(os.environ); e.update(env or {})
    out = subprocess.run([exe, *args], capture_output=True, text=True, env=e, timeout=300).stdout
    res = [l for l in out.splitlines() if l.startswith("RESULT")]
    last_log[:] = [l[4:] for l in out.splitlines() if l.startswith("LOG")]
    return (res[0].split() if res else ["RESULT", "none"]), [l[4:] for l in out.splitlines() if l.startswith("LOG")]
checks = []
last_log = []
def check(n, ok, extra=""):
    checks.append((n, ok, extra))
    if not ok: print("--- log for failing test:", n); [print("   ", l) for l in last_log[-12:]]
r, _ = run("dns", "test.halcyon"); check("DNS: name via CNAME -> 10.9.0.1", r[1:] == ["1", "10.9.0.1"])
r, lg = run("dns", "nope.halcyon"); check("DNS: unknown name reported", r[1] == "0" and any("No such host" in l for l in lg))
r, _ = run("get", "test.halcyon", "18080", "/page.html"); check("HTTP: page by name, status 200, exact body", r[1] == "200" and int(r[2]) == len(page) and r[3] == hashlib.sha1(page).hexdigest())
t = time.time(); r, lg = run("get", "10.9.0.1", "18080", "/big.bin")
check("HTTP: big file file intact (SHA-1)", r[1] == "200" and r[3] == hashlib.sha1(big).hexdigest(), f"{time.time()-t:.1f}s")
for loss in ("20", "7"):
    t = time.time(); r, lg = run("get", "10.9.0.1", "18080", "/big.bin", env={"LOSS": loss})
    check(f"HTTP: big file with 1-in-{loss} packet loss", r[1] == "200" and r[3] == hashlib.sha1(big).hexdigest(), f"{time.time()-t:.1f}s")
for path in ("/gz", "/chunk", "/gzchunk"):
    r, lg = run("get", "10.9.0.1", "18080", path); check(f"HTTP: {path[1:]} body decoded intact", r[1] == "200" and r[3] == hashlib.sha1(big).hexdigest(), next((l for l in lg if "Unzipped" in l), ""))
conns.clear()
out = subprocess.run([exe, "seq", "test.halcyon", "18080", "-", "/page.html", "/gz", "/chunk", "/page.html"], capture_output=True, text=True, timeout=300).stdout
res = [l.split() for l in out.splitlines() if l.startswith("RESULT")]; logs = [l for l in out.splitlines() if l.startswith("LOG")]
check("keep-alive: 4 requests, all intact", len(res) == 4 and res[0][3] == hashlib.sha1(page).hexdigest() and all(r[3] == hashlib.sha1(big).hexdigest() for r in res[1:3]) and res[3][3] == hashlib.sha1(page).hexdigest())
check("keep-alive: one connection reused", len(conns) == 1 and sum("same connection" in l for l in logs) == 3, f"{len(conns)} connection(s)")
out = subprocess.run([exe, "seq", "test.halcyon", "18080", "-", "/echo1", "/login", "/echo2", "/logout", "/echo3", "POST:/form"], capture_output=True, text=True, timeout=300).stdout
res = [l.split(" ", 4) for l in out.splitlines() if l.startswith("RESULT")]
txt = [r[4] if len(r) > 4 else "" for r in res]
check("cookies: none at first", txt[0] == "cookie:")
check("cookies: sent after login", "session=abc123" in txt[2] and "theme=dark" in txt[2] and "other=" not in txt[2], txt[2])
check("cookies: removed by Max-Age=0", "session" not in txt[4] and "theme=dark" in txt[4], txt[4])
out = subprocess.run([exe, "seq", "test.halcyon", "18080", "-", "/expiry", "/echo4"], capture_output=True, text=True, timeout=300).stdout
e4 = [l.split(" ", 4) for l in out.splitlines() if l.startswith("RESULT")][-1]; e4 = e4[4] if len(e4) > 4 else ""
check("cookies: expired dropped, future kept", "keep=2" in e4 and "later=3" in e4 and "old=" not in e4, e4)
check("POST: form body and type", txt[5] == "posted:a=1&b=two+words type:application/x-www-form-urlencoded", txt[5])
def via(env, path="/old/page.html"):
    out = subprocess.run([exe, "seq", "oldsite.halcyon", "80", "-", path], capture_output=True, text=True, timeout=120, env=dict(os.environ, **env)).stdout
    res = [l.split(" ", 4) for l in out.splitlines() if l.startswith("RESULT")]; v = [l for l in out.splitlines() if l.startswith("VIA")]
    return (res[0][1] if res else "none"), (res[0][4] if res and len(res[0]) > 4 else ""), (v[0][4:] if v else ""), [l for l in out.splitlines() if l.startswith("LOG")]
st, body, v, lg = via({"PROXY1": "test.halcyon:18091", "PROXY2": "test.halcyon:18092"})
check("proxy: primary used, full address sent", st == "200" and body == "proxied 18091 http://oldsite.halcyon/old/page.html host=oldsite.halcyon" and v == "0", body)
st, body, v, lg = via({"PROXY1": "test.halcyon:18099", "PROXY2": "test.halcyon:18092"})
check("proxy: primary refuses -> secondary", st == "200" and body.startswith("proxied 18092") and v == "1" and any("trying the secondary" in l for l in lg), body)
st, body, v, lg = via({"PROXY1": "nowhere.halcyon:18091", "PROXY2": "test.halcyon:18092"})
check("proxy: primary name unknown -> secondary", st == "200" and body.startswith("proxied 18092") and v == "1", body)
st, body, v, lg = via({"PROXY1": "test.halcyon:18099", "PROXY2": "test.halcyon:18098"})
check("proxy: both down -> clean failure", st == "0" and any("unreachable too" in l for l in lg), " / ".join(l[6:] for l in lg[-2:]))
st, body, v, lg = via({"PROXY1": "test.halcyon:18091"}, "/empty11")
check("proxy: empty reply -> asked again HTTP/1.0", st == "200" and body.startswith("proxied 18091") and any("HTTP/1.0" in l for l in lg), body)
st, body, v, lg = via({"PROXY1": "test.halcyon:18091"}, "/lfonly")
check("proxy: headers ending in a bare LF -> page kept", st == "200" and "Old server page" in body, body)
st, body, v, lg = via({"PROXY1": "test.halcyon:18091"}, "/http09")
check("proxy: no headers at all -> whole reply is the page", st == "200" and "HTTP 0.9 style page" in body, body)
st, body, v, lg = via({"PROXY1": "", "PROXY2": "test.halcyon:18092"})
check("proxy: only a secondary set -> used", st == "200" and body.startswith("proxied 18092"), body)
r, _ = run("get", "10.9.0.1", "18080", "/missing"); check("HTTP: missing page -> 404", r[1] == "404")
r, lg = run("get", "10.9.0.1", "9", "/"); check("TCP: closed port -> connection refused", r[1] == "0" and any("refused" in l for l in lg))
for n, ok, x in checks: print(f"{n:44s} {'PASS' if ok else 'FAIL'} {x}")
srv.shutdown(); sh("ip link del htun0")
sys.exit(0 if all(ok for _, ok, _ in checks) else 1)
