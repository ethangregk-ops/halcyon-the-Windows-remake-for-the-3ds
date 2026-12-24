#!/usr/bin/env python3
"""Tests Halcyon's TLS 1.2 client against OpenSSL (Python's ssl module) over a TUN
interface: RSA and ECDSA certificate chains verified against a test root, a large
download, packet loss, untrusted and wrong-name certificates, and a server with no
cipher suite in common."""
import hashlib, http.server, os, socket, socketserver, ssl, subprocess, sys, tempfile, threading, time
from scapy.all import DNS, DNSRR
exe = sys.argv[1]
def sh(c): subprocess.run(c, shell=True, capture_output=True)
sh("ip link del htun0"); sh("ip tuntap add dev htun0 mode tun"); sh("ip addr add 10.9.0.1/24 dev htun0"); sh("ip link set htun0 up")
d = tempfile.mkdtemp(); __import__("atexit").register(__import__("shutil").rmtree, d, True)
import datetime as dt
from cryptography import x509
from cryptography.x509.oid import NameOID
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import rsa, ec
def cert(cn, key, issuer, ikey, ca, san=None):
    n = lambda c: x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, c)])
    b = (x509.CertificateBuilder().subject_name(n(cn)).issuer_name(n(issuer)).public_key(key.public_key()).serial_number(x509.random_serial_number())
         .not_valid_before(dt.datetime.now() - dt.timedelta(days=1)).not_valid_after(dt.datetime.now() + dt.timedelta(days=2))
         .add_extension(x509.BasicConstraints(ca=ca, path_length=None), critical=True))
    if san: b = b.add_extension(x509.SubjectAlternativeName([x509.DNSName(s) for s in san]), critical=False)
    return b.sign(ikey, hashes.SHA256())
pem = lambda c: c.public_bytes(serialization.Encoding.PEM)
def keyfile(k, p): open(p, "wb").write(k.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
rk = rsa.generate_private_key(public_exponent=65537, key_size=2048); ik = ec.generate_private_key(ec.SECP384R1())
rootc = cert("Halcyon Test Root", rk, "Halcyon Test Root", rk, True); interc = cert("Halcyon Test CA", ik, "Halcyon Test Root", rk, True)
open(f"{d}/root.der", "wb").write(rootc.public_bytes(serialization.Encoding.DER))
lk = rsa.generate_private_key(public_exponent=65537, key_size=2048); ek = ec.generate_private_key(ec.SECP256R1())
keyfile(lk, f"{d}/rsa.key"); keyfile(ek, f"{d}/ec.key"); keyfile(ek, f"{d}/self.key")
open(f"{d}/rsa.crt", "wb").write(pem(cert("secure.halcyon", lk, "Halcyon Test CA", ik, False, ["secure.halcyon"])) + pem(interc))
open(f"{d}/ec.crt", "wb").write(pem(cert("secure.halcyon", ek, "Halcyon Test CA", ik, False, ["secure.halcyon"])) + pem(interc))
open(f"{d}/self.crt", "wb").write(pem(cert("secure.halcyon", ek, "secure.halcyon", ek, False, ["secure.halcyon"])))
ROOT = f"{d}/root.der"
root = tempfile.mkdtemp(); __import__("atexit").register(__import__("shutil").rmtree, root, True)
page = b"<html><head><title>Secure test</title></head><body><p>Hello over TLS.</p></body></html>\n"
big = os.urandom(150 * 1024)
open(f"{root}/page.html", "wb").write(page); open(f"{root}/big.bin", "wb").write(big)
class H(http.server.SimpleHTTPRequestHandler):
    def __init__(s, *a, **k): super().__init__(*a, directory=root, **k)
    def log_message(s, *a): pass
    def do_POST(s):                                          # an answer that comes in pieces, as Claude's does
        b = s.rfile.read(int(s.headers["Content-Length"])); s.protocol_version = "HTTP/1.1"; s.send_response(200); s.send_header("Content-Type", "text/event-stream"); s.send_header("Transfer-Encoding", "chunked"); s.end_headers()
        for x in (f"{len(b)} {hashlib.sha1(b).hexdigest()} {s.headers.get('x-api-key')} {s.headers['Content-Type']}\n", "data: two\n", "data: three\n"): s.wfile.write(b"%x\r\n%s\r\n" % (len(x), x.encode())); s.wfile.flush(); time.sleep(0.15)
        s.wfile.write(b"0\r\n\r\n")
socketserver.ThreadingTCPServer.allow_reuse_address = True
handshakes = {}
def serve(port, cert, key, ciphers, client_cert=None, curve="X25519"):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    if client_cert: ctx.verify_mode = client_cert; ctx.load_verify_locations(cadata=rootc.public_bytes(serialization.Encoding.PEM).decode())
    ctx.minimum_version = ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    ctx.load_cert_chain(cert, key); ctx.set_ciphers(ciphers); ctx.set_ecdh_curve(curve)
    class S(socketserver.ThreadingTCPServer):
        def get_request(self):
            s, a = self.socket.accept()
            try:
                t = ctx.wrap_socket(s, server_side=True)
                handshakes[port] = (t.version(), t.cipher()[0])
                return t, a
            except Exception as e:
                handshakes[port] = ("failed", str(e)[:60]); s.close(); raise
    srv = S(("10.9.0.1", port), H); srv.daemon_threads = True
    threading.Thread(target=srv.serve_forever, daemon=True).start()
serve(4431, f"{d}/rsa.crt", f"{d}/rsa.key", "ECDHE-RSA-AES128-GCM-SHA256")
serve(4432, f"{d}/ec.crt", f"{d}/ec.key", "ECDHE-ECDSA-AES128-GCM-SHA256")
serve(4433, f"{d}/rsa.crt", f"{d}/rsa.key", "ECDHE-RSA-AES128-SHA256")           # nothing in common (CBC only)
serve(4434, f"{d}/self.crt", f"{d}/self.key", "ECDHE-ECDSA-AES128-GCM-SHA256")     # self-signed
serve(4435, f"{d}/rsa.crt", f"{d}/rsa.key", "ECDHE-RSA-AES128-GCM-SHA256", ssl.CERT_OPTIONAL)   # asks for a client certificate (like smtp.gmail.com)
serve(4436, f"{d}/rsa.crt", f"{d}/rsa.key", "ECDHE-RSA-AES128-GCM-SHA256", ssl.CERT_REQUIRED)   # insists on one
serve(4437, f"{d}/rsa.crt", f"{d}/rsa.key", "ECDHE-RSA-AES128-GCM-SHA256", curve="prime256v1")   # P-256 only (like play.podtrac.com)
serve(4438, f"{d}/ec.crt", f"{d}/ec.key", "ECDHE-ECDSA-AES128-GCM-SHA256", curve="secp384r1")   # P-384 only
serve(4450, f"{d}/rsa.crt", f"{d}/rsa.key", "ECDHE-RSA-AES256-GCM-SHA384")
serve(4451, f"{d}/ec.crt", f"{d}/ec.key", "ECDHE-ECDSA-AES256-GCM-SHA384")
serve(4452, f"{d}/rsa.crt", f"{d}/rsa.key", "ECDHE-RSA-CHACHA20-POLY1305")
serve(4453, f"{d}/ec.crt", f"{d}/ec.key", "ECDHE-ECDSA-CHACHA20-POLY1305")
# TLS 1.3 servers (openssl s_server serves the files in `root`)
open(f"{d}/chain.pem", "wb").write(pem(interc))
open(f"{d}/rsa1.crt", "wb").write(pem(cert("secure.halcyon", lk, "Halcyon Test CA", ik, False, ["secure.halcyon"])))
open(f"{d}/ec1.crt", "wb").write(pem(cert("secure.halcyon", ek, "Halcyon Test CA", ik, False, ["secure.halcyon"])))
procs = []
def s13(port, kind, extra):
    c = f"exec openssl s_server -quiet -WWW -accept 10.9.0.1:{port} -cert {d}/{kind}1.crt -key {d}/{kind}.key -cert_chain {d}/chain.pem -tls1_3 {extra}"
    procs.append(subprocess.Popen(c, shell=True, cwd=root, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
s13(4460, "rsa", "")
s13(4461, "ec", "-ciphersuites TLS_CHACHA20_POLY1305_SHA256")
s13(4462, "rsa", "-ciphersuites TLS_AES_256_GCM_SHA384")
s13(4463, "rsa", "-groups P-256")
s13(4464, "ec", "-groups P-384 -ciphersuites TLS_AES_256_GCM_SHA384")
s13(4465, "rsa", "-verify 1 -CAfile " + f"{d}/chain.pem")
__import__("atexit").register(lambda: [p.kill() for p in procs])
def dns():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("10.9.0.1", 53))
    while True:
        q, a = s.recvfrom(600); q = DNS(q)
        s.sendto(bytes(DNS(id=q.id, qr=1, rd=1, ra=1, qd=q.qd, an=[DNSRR(rrname=q.qd.qname, type="A", rdata="10.9.0.1", ttl=60)])), a)
threading.Thread(target=dns, daemon=True).start()
time.sleep(1.5)
def run(*args, env=None):
    e = dict(os.environ); e.update(env or {})
    out = subprocess.run([exe, *args], capture_output=True, text=True, env=e, timeout=300).stdout
    res = [l for l in out.splitlines() if l.startswith("RESULT")]
    return (res[0].split() if res else ["RESULT", "none"]), [l[4:] for l in out.splitlines() if l.startswith("LOG")]
checks = []
def check(n, ok, x="", lg=None):
    checks.append((n, ok, x))
    if not ok and lg: print("--- log:", n); [print("   ", l) for l in lg[-8:]]
r, lg = run("get", "secure.halcyon", "4431", "/page.html", "s", ROOT)
check("RSA chain verified: exact body", r[1] == "200" and any("Verified by added root" in l for l in lg) and r[3] == hashlib.sha1(page).hexdigest(), str(handshakes.get(4431)), lg)
r, lg = run("get", "secure.halcyon", "4432", "/page.html", "s", ROOT)
check("ECDSA chain verified: exact body", r[1] == "200" and any("Verified by added root" in l for l in lg) and r[3] == hashlib.sha1(page).hexdigest(), str(handshakes.get(4432)), lg)
t = time.time(); r, lg = run("get", "secure.halcyon", "4431", "/big.bin", "s", ROOT)
check("150 KB over TLS intact (SHA-1)", r[1] == "200" and r[3] == hashlib.sha1(big).hexdigest(), f"{time.time()-t:.1f}s", lg)
t = time.time(); r, lg = run("get", "secure.halcyon", "4431", "/big.bin", "s", ROOT, env={"LOSS": "20"})
check("150 KB over TLS with 1-in-20 loss", r[1] == "200" and r[3] == hashlib.sha1(big).hexdigest(), f"{time.time()-t:.1f}s", lg)
r, lg = run("get", "secure.halcyon", "4433", "/page.html", "s", ROOT)
check("no common cipher -> clean failure (-1)", r[1] == "-1", next((l for l in lg if "TLS" in l), ""), lg)
r, lg = run("get", "secure.halcyon", "4431", "/page.html", "s")
check("unknown root -> stopped (-2)", r[1] == "-2", next((l for l in lg if "trusted" in l), ""), lg)
r, lg = run("get", "secure.halcyon", "4434", "/page.html", "s", ROOT)
check("self-signed -> stopped (-2)", r[1] == "-2", next((l for l in lg if "trusted" in l), ""), lg)
r, lg = run("get", "secure.halcyon", "4434", "/page.html", "i", ROOT)
check("self-signed, user allows -> page", r[1] == "200" and any("NOT verified" in l for l in lg), "", lg)
r, lg = run("get", "other.halcyon", "4432", "/page.html", "s", ROOT)
check("wrong hostname -> stopped (-2)", r[1] == "-2", next((l for l in lg if "trusted" in l), ""), lg)
r, lg = run("get", "secure.halcyon", "4435", "/page.html", "s", ROOT)
check("optional client certificate: answered with none", r[1] == "200" and r[3] == hashlib.sha1(page).hexdigest() and any("client certificate" in l for l in lg), str(handshakes.get(4435)), lg)
r, lg = run("get", "secure.halcyon", "4436", "/page.html", "s", ROOT)
check("required client certificate: clean failure", r[1] == "-1", next((l for l in lg if "TLS" in l and "fail" in l.lower()), ""), lg)
r, lg = run("get", "secure.halcyon", "4437", "/page.html", "s", ROOT)
check("P-256 key exchange (RSA): exact body", r[1] == "200" and r[3] == hashlib.sha1(page).hexdigest() and any("P-256" in l for l in lg), next((l for l in lg if "Key exchange" in l), ""), lg)
r, lg = run("get", "secure.halcyon", "4438", "/page.html", "s", ROOT)
check("P-384 key exchange (ECDSA): exact body", r[1] == "200" and r[3] == hashlib.sha1(page).hexdigest() and any("P-384" in l for l in lg), next((l for l in lg if "Key exchange" in l), ""), lg)
for port, name in ((4450, "1.2 RSA AES-256-GCM"), (4451, "1.2 ECDSA AES-256-GCM"), (4452, "1.2 RSA ChaCha20"), (4453, "1.2 ECDSA ChaCha20")):
    r, lg = run("get", "secure.halcyon", str(port), "/page.html", "s", ROOT)
    check(name + ": exact body", r[1] == "200" and r[3] == hashlib.sha1(page).hexdigest(), str(handshakes.get(port)), lg)
for port, name, want in ((4460, "1.3 RSA (PSS) AES-128-GCM", "AES-128-GCM"), (4461, "1.3 ECDSA ChaCha20", "ChaCha20"), (4462, "1.3 AES-256-GCM-SHA384", "AES-256-GCM"),
                         (4463, "1.3 retry for P-256", "P-256"), (4464, "1.3 P-384 + SHA-384", "P-384"), (4465, "1.3 client certificate asked", "TLS 1.3")):
    r, lg = run("get", "secure.halcyon", str(port), "/page.html", "s", ROOT)
    check(name + ": exact body", r[1] == "200" and r[3] == hashlib.sha1(page).hexdigest() and any("TLS 1.3" in l and want in l for l in lg) and not any("TLS 1.2" in l for l in lg),
          next((l for l in lg if "TLS 1.3" in l), ""), lg)
t = time.time(); r, lg = run("get", "secure.halcyon", "4460", "/big.bin", "s", ROOT, env={"LOSS": "20"})
check("1.3: 150 KB with 1-in-20 loss", r[1] == "200" and r[3] == hashlib.sha1(big).hexdigest(), f"{time.time()-t:.1f}s", lg)
r, lg = run("get", "other.halcyon", "4460", "/page.html", "s", ROOT)
check("1.3: wrong hostname -> stopped, no 1.2 retry", r[1] == "-2" and not any("Trying again" in l for l in lg), next((l for l in lg if "trusted" in l), ""), lg)
post = lambda n: subprocess.run([exe, "post", "secure.halcyon", "4432", "/v1/messages", ROOT, str(n)], capture_output=True, text=True, timeout=60).stdout
for n in (300, 60000):
    want = hashlib.sha1(bytes(97 + i % 26 for i in range(n))).hexdigest(); out = post(n)
    if "STATUS 200" not in out or "END 0" not in out: print("OUT", repr(out[-700:]))
    check(f"streamed POST, {n} bytes: whole, and the key not kept", "STATUS 200 kept 0 left 0" in out and f"{n} {want} sk-secret application/json" in out and "data: three" in out and "END 0" in out, "", out.splitlines())
for n, ok, x in checks: print(f"{n:42s} {'PASS' if ok else 'FAIL'}  {x}")
sh("ip link del htun0")
sys.exit(0 if all(ok for _, ok, _ in checks) else 1)
