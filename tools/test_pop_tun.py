#!/usr/bin/env python3
"""Tests Inbox's email (mail.c, reading only): POP3 over TLS against a small POP3 server wrapped in
OpenSSL, over a TUN interface. Sign-in, refused passwords, the message list (newest first,
encoded headers decoded), and reading messages: plain, quoted-printable, base64, multipart
(the text part chosen), HTML reduced to text, dot-stuffed lines. Nothing may be deleted."""
import os, socket, ssl, subprocess, sys, tempfile, threading, time, base64
from scapy.all import DNS, DNSRR
exe = sys.argv[1]
def sh(c): subprocess.run(c, shell=True, capture_output=True)
sh("ip link del htun0"); sh("ip tuntap add dev htun0 mode tun"); sh("ip addr add 10.9.0.1/24 dev htun0"); sh("ip link set htun0 up")
d = tempfile.mkdtemp(); __import__("atexit").register(__import__("shutil").rmtree, d, True)
import datetime as dt
from cryptography import x509
from cryptography.x509.oid import NameOID
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import rsa
def cert(cn, key, issuer, ikey, ca, san=None):
    n = lambda c: x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, c)])
    b = (x509.CertificateBuilder().subject_name(n(cn)).issuer_name(n(issuer)).public_key(key.public_key()).serial_number(x509.random_serial_number())
         .not_valid_before(dt.datetime.now() - dt.timedelta(days=30)).not_valid_after(dt.datetime.now() + dt.timedelta(days=2))
         .add_extension(x509.BasicConstraints(ca=ca, path_length=None), critical=True))
    if san: b = b.add_extension(x509.SubjectAlternativeName([x509.DNSName(s) for s in san]), critical=False)
    return b.sign(ikey, hashes.SHA256())
rk = rsa.generate_private_key(public_exponent=65537, key_size=2048); lk = rsa.generate_private_key(public_exponent=65537, key_size=2048)
rootc = cert("Halcyon Test Root", rk, "Halcyon Test Root", rk, True)
open(f"{d}/root.der", "wb").write(rootc.public_bytes(serialization.Encoding.DER))
open(f"{d}/l.key", "wb").write(lk.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
open(f"{d}/l.crt", "wb").write(cert("pop.halcyon", lk, "Halcyon Test Root", rk, False, ["pop.halcyon"]).public_bytes(serialization.Encoding.PEM))
open(f"{d}/g.crt", "wb").write(cert("oauth2.googleapis.com", lk, "Halcyon Test Root", rk, False, ["oauth2.googleapis.com"]).public_bytes(serialization.Encoding.PEM))
# a stand-in for Google's token endpoint: refresh token -> access token
import json, urllib.parse, http.server, socketserver
CLIENT, SECRET, REFRESH = "123-abc.apps.googleusercontent.com", "GOCSPX-test", "1//0gTestRefresh/+="
tokens = []; token_posts = []
class T(http.server.BaseHTTPRequestHandler):
    def log_message(s, *a): pass
    def do_POST(s):
        f = urllib.parse.parse_qs(s.rfile.read(int(s.headers["Content-Length"])).decode()); token_posts.append(f)
        g = lambda k: f.get(k, [""])[0]
        if s.path != "/token" or g("grant_type") != "refresh_token": r, code = {"error": "unsupported_grant_type"}, 400
        elif g("client_id") != CLIENT or g("client_secret") != SECRET: r, code = {"error": "invalid_client", "error_description": "The OAuth client was not found."}, 401
        elif g("refresh_token") != REFRESH: r, code = {"error": "invalid_grant", "error_description": "Token has been expired or revoked."}, 400
        else:
            t = "ya29.test-" + os.urandom(6).hex(); tokens.append(t)
            r, code = {"access_token": t, "expires_in": 3599, "scope": "https://mail.google.com/", "token_type": "Bearer"}, 200
        b = json.dumps(r, indent=2).encode()
        s.send_response(code); s.send_header("Content-Type", "application/json; charset=utf-8"); s.send_header("Content-Length", str(len(b))); s.end_headers(); s.wfile.write(b)
def token_server():
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    ctx.load_cert_chain(f"{d}/g.crt", f"{d}/l.key"); ctx.set_ecdh_curve("X25519")
    socketserver.TCPServer.allow_reuse_address = True
    srv = socketserver.ThreadingTCPServer(("10.9.0.1", 443), T); srv.socket = ctx.wrap_socket(srv.socket, server_side=True); srv.serve_forever()
threading.Thread(target=token_server, daemon=True).start()

M = []
M.append(b"From: Ada Lovelace <ada@example.com>\r\nSubject: Plain hello\r\nDate: Mon, 1 Jun 2026 10:00:00 +0000\r\n\r\nHello from the first message.\r\n.leading dot line\r\nBye.\r\n")
M.append(b"From: \"Bob Q\" <bob@example.com>\r\nSubject: =?UTF-8?B?" + base64.b64encode("Caf\u00e9 menu \u2013 today".encode()) + b"?=\r\nDate: Tue, 2 Jun 2026\r\n"
         b"Content-Type: text/plain; charset=utf-8\r\nContent-Transfer-Encoding: quoted-printable\r\n\r\nSoup =E2=80=93 tomato, a very long line that is soft=\r\n broken here.\r\n")
M.append(b"From: =?iso-8859-1?Q?Ren=E9e?= <renee@example.com>\r\nSubject: Multipart\r\n MIME test\r\nMIME-Version: 1.0\r\n"
         b"Content-Type: multipart/alternative; boundary=\"XYZ\"\r\n\r\npreamble\r\n--XYZ\r\nContent-Type: text/html\r\n\r\n<p>HTML version</p>\r\n"
         b"--XYZ\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Transfer-Encoding: base64\r\n\r\n" + base64.encodebytes(b"The plain text part.\nSecond line.\n").replace(b"\n", b"\r\n") + b"--XYZ--\r\n")
M.append(b"From: news@example.com\r\nSubject: Only HTML\r\nContent-Type: text/html\r\n\r\n<html><body><p>Hello&nbsp;<b>world</b> &amp; friends</p><br>Next line</body></html>\r\n")
M.append(b"From: old@example.com\r\nSubject: Latin-1 body\r\nContent-Type: text/plain; charset=iso-8859-1\r\n\r\nA na\xefve caf\xe9 \x93quote\x94.\r\n")
PNG = os.urandom(70000); TXT = b"line one\r\nline two\r\n"
M.append(b"From: Pat <pat@example.com>\r\nSubject: Photos\r\nMessage-ID: <abc123@example.com>\r\nMIME-Version: 1.0\r\n"
         b"Content-Type: multipart/mixed; boundary=OUT\r\n\r\n--OUT\r\nContent-Type: multipart/alternative; boundary=IN\r\n\r\n"
         b"--IN\r\nContent-Type: text/plain\r\n\r\nHere are the photos.\r\n--IN\r\nContent-Type: text/html\r\n\r\n<p>Here are the photos.</p>\r\n--IN--\r\n"
         b"--OUT\r\nContent-Type: image/png; name=\"beach.png\"\r\nContent-Disposition: attachment; filename=\"beach.png\"\r\nContent-Transfer-Encoding: base64\r\n\r\n"
         + base64.encodebytes(PNG).replace(b"\n", b"\r\n") +
         b"--OUT\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Disposition: attachment; filename*=utf-8''caf%C3%A9%20notes.txt\r\n\r\n" + TXT +
         b"--OUT--\r\n")
deleted = []
def session(c):
    f = c.makefile("rb")
    def say(s): c.sendall(s if isinstance(s, bytes) else s.encode())
    say("+OK Halcyon test POP3\r\n"); user = None; auth = False
    while True:
        l = f.readline()
        if not l: return
        cmd = l.decode().strip().split(" "); v = cmd[0].upper()
        if v == "USER": user = cmd[1]; say("+OK\r\n")
        elif v == "PASS":
            if user == "me@example.com" and " ".join(cmd[1:]) == "s3cret pass": auth = True; say("+OK signed in\r\n")
            else: say("-ERR [AUTH] Username and password not accepted.\r\n")
        elif v == "AUTH" and len(cmd) > 2 and cmd[1].upper() == "XOAUTH2":
            raw = base64.b64decode(cmd[2]).decode(); parts = dict(x.split("=", 1) for x in raw.split("\x01") if "=" in x)
            ok = parts.get("user") == "me@gmail.test" and parts.get("auth", "").startswith("Bearer ") and parts["auth"][7:] in tokens and raw.endswith("\x01\x01")
            if ok: auth = True; say("+OK Welcome.\r\n")
            else:
                say("+ " + base64.b64encode(json.dumps({"status": "401", "schemes": "bearer", "scope": "https://mail.google.com/"}).encode()).decode() + "\r\n")
                f.readline(); say("-ERR [AUTH] Invalid credentials (Failure)\r\n")
        elif not auth: say("-ERR sign in first\r\n")
        elif v == "STAT": say(f"+OK {len(M)} {sum(map(len, M))}\r\n")
        elif v in ("TOP", "RETR"):
            n = int(cmd[1]); m = M[n - 1]
            if v == "TOP": m = m.split(b"\r\n\r\n")[0] + b"\r\n\r\n"
            body = b"\r\n".join((b"." + x if x.startswith(b".") else x) for x in m.split(b"\r\n"))
            say(b"+OK\r\n" + body + (b"" if body.endswith(b"\r\n") else b"\r\n") + b".\r\n")
        elif v == "DELE": deleted.append(cmd[1]); say("+OK\r\n")
        elif v == "UIDL": n = int(cmd[1]); say(f"+OK {n} uid-{n}-of-{len(M)}\r\n")
        elif v == "QUIT": say("+OK bye\r\n"); return
        else: say("-ERR unknown\r\n")
def server():
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    ctx.load_cert_chain(f"{d}/l.crt", f"{d}/l.key"); ctx.set_ecdh_curve("X25519")
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(("10.9.0.1", 995)); s.listen(5)
    while True:
        c, _ = s.accept()
        try: t = ctx.wrap_socket(c, server_side=True)
        except Exception: c.close(); continue
        threading.Thread(target=lambda: (session(t), t.close()), daemon=True).start()
threading.Thread(target=server, daemon=True).start()
def dns():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("10.9.0.1", 53))
    while True:
        q, a = s.recvfrom(600); q = DNS(q)
        s.sendto(bytes(DNS(id=q.id, qr=1, rd=1, ra=1, qd=q.qd, an=[DNSRR(rrname=q.qd.qname, type="A", rdata="10.9.0.1", ttl=60)])), a)
threading.Thread(target=dns, daemon=True).start()
time.sleep(1.0)
if os.environ.get("POP_SERVE"):                       # serve for the simulator: the test root goes to POP_SERVE
    __import__("shutil").copy(f"{d}/root.der", os.environ["POP_SERVE"]); time.sleep(float(os.environ.get("POP_SECS", "60"))); sh("ip link del htun0"); sys.exit(0)
def run(*a):
    return subprocess.run([exe, "pop", "pop.halcyon", "995", *a], capture_output=True, text=True, encoding="latin-1", timeout=120).stdout
checks = []
def check(n, ok, extra=""): checks.append((n, ok, extra))
ROOT = f"{d}/root.der"
out = run("me@example.com", "wrong", ROOT)
check("wrong password refused, server's reason shown", "COUNT 0" in out and "not accepted" in out, next((l for l in out.splitlines() if "refused" in l), ""))
out = run("me@example.com", "s3cret pass", ROOT, "1")
items = [l[5:].split("|") for l in out.splitlines() if l.startswith("ITEM ")]
check("signed in, 6 messages listed newest first", "COUNT 1 6 6" in out and [i[0] for i in items] == ["6", "5", "4", "3", "2", "1"], str([i[0] for i in items]))
by = {i[0]: i for i in items}
check("From shortened to the name", by.get("1", ["", ""])[1] == "Ada Lovelace" and by.get("2", ["", ""])[1] == "Bob Q", by.get("2", ["", ""])[1])
check("=?UTF-8?B?...?= subject decoded", by.get("2", ["", "", ""])[2] == "Caf\xe9 menu - today", by.get("2", ["", "", ""])[2])
check("=?iso-8859-1?Q?...?= name decoded", by.get("3", ["", ""])[1] == "Ren\xe9e", by.get("3", ["", ""])[1])
check("folded subject unfolded", by.get("3", ["", "", ""])[2] == "Multipart MIME test", by.get("3", ["", "", ""])[2])
body = out.split("READ ", 1)[1] if "READ " in out else ""
check("plain message read, dots unstuffed", body.startswith("1 ") and ".leading dot line" in body and "..leading" not in body and "Subject: Plain hello" in body)
out = run("me@example.com", "s3cret pass", ROOT, "2"); body = out.split("READ ", 1)[1] if "READ " in out else ""
check("quoted-printable decoded, soft breaks joined", "Soup - tomato, a very long line that is soft broken here." in body, body[:200].replace("\n", " | "))
out = run("me@example.com", "s3cret pass", ROOT, "3"); body = out.split("READ ", 1)[1] if "READ " in out else ""
check("multipart: the base64 text/plain part", "The plain text part.\nSecond line." in body and "HTML version" not in body and "preamble" not in body, body[:200].replace("\n", " | "))
out = run("me@example.com", "s3cret pass", ROOT, "4"); body = out.split("READ ", 1)[1] if "READ " in out else ""
check("HTML-only message shown as text", "Hello world & friends" in body and "Next line" in body and "<" not in body.split("\n\n", 1)[-1], body[:200].replace("\n", " | "))
out = run("me@example.com", "s3cret pass", ROOT, "5"); body = out.split("READ ", 1)[1] if "READ " in out else ""
check("ISO-8859-1 body shown with its accents", 'A na\xefve caf\xe9 "quote".' in body, body[:200].replace("\n", " | "))
out = subprocess.run([exe, "pop", "pop.halcyon", "995", "me@example.com", "s3cret pass", "/nonexistent"], capture_output=True, text=True, encoding="latin-1", timeout=120).stdout
check("untrusted certificate: not connected", "COUNT 0" in out, next((l for l in out.splitlines() if "Secure" in l), ""))
# Google sign-in
genv = {"OAUTH_ID": CLIENT, "OAUTH_SECRET": SECRET, "OAUTH_REFRESH": REFRESH}
def grun(user, env, *a):
    e = dict(os.environ); e.update(env)
    return subprocess.run([exe, "pop", "pop.halcyon", "995", user, "", ROOT, *a], capture_output=True, text=True, encoding="latin-1", timeout=120, env=e).stdout
n0 = len(token_posts); out = grun("me@gmail.test", genv, "3")
check("Google sign-in: token fetched, XOAUTH2 accepted", "COUNT 1 6 6" in out and len(token_posts) == n0 + 1, next((l for l in out.splitlines() if "LOG 0" in l), ""))
check("Google sign-in: refresh token sent URL-encoded intact", token_posts and token_posts[-1].get("refresh_token") == [REFRESH])
body = out.split("READ ", 1)[1] if "READ " in out else ""
check("Google sign-in: reading a message reuses the token", "The plain text part." in body and len(token_posts) == n0 + 1, f"{len(token_posts) - n0} token request(s)")
out = grun("recent:me@gmail.test", genv)
check("recent: refused with a token -> plain address", "COUNT 1 6 6" in out, next((l for l in out.splitlines() if "LOG 0" in l), ""))
out = grun("me@gmail.test", dict(genv, OAUTH_REFRESH="1//revoked"))
check("revoked refresh token: clear message", "COUNT 0" in out and "expired or was removed" in out, next((l for l in out.splitlines() if "LOG 0" in l), ""))
out = grun("me@gmail.test", dict(genv, OAUTH_SECRET="wrong"))
check("wrong client secret: clear message", "COUNT 0" in out and "client ID" in out, next((l for l in out.splitlines() if "LOG 0" in l), ""))
out = grun("other@gmail.test", genv)
check("Gmail refusing the token: reason shown", "COUNT 0" in out and "refused the Google sign-in" in out and "Invalid credentials" in out, next((l for l in out.splitlines() if "refused" in l), ""))
# attachments
out = run("me@example.com", "s3cret pass", ROOT, "6"); body = out.split("READ ", 1)[1] if "READ " in out else ""
import hashlib
att = {l.split()[0] + l.split()[1]: l.split() for l in out.splitlines() if l.startswith("ATT")}
check("multipart/mixed: text shown, attachments listed", "Here are the photos." in body and "beach.png" in body and "[1]" in body and "[2]" in body and "<p>" not in body, body[:160].replace("\n", " | "))
check("attachment 1 (base64 PNG) exact", att.get("ATT00", [""] * 5)[2:] == ["beach.png", str(len(PNG)), hashlib.sha1(PNG).hexdigest()], str(att.get("ATT00")))
check("attachment 2 (filename*=utf-8, 8-bit) exact", att.get("ATT01", [""] * 6)[2:] == ["caf\xe9", "notes.txt", str(len(TXT) - 2), hashlib.sha1(TXT[:-2]).hexdigest()], str(att.get("ATT01")))   # the CRLF before a boundary belongs to the boundary (RFC 2046)
check("attachments fetched again after the memory was reused", att.get("ATT10", [0, 0])[2:] == att.get("ATT00", [1, 1])[2:] and att.get("ATT11", [0, 0])[2:] == att.get("ATT01", [1, 1])[2:])
msg = next((l[4:] for l in out.splitlines() if l.startswith("MSG ")), "")
check("for Reply: sender's address, name, Message-ID", msg == "pat@example.com|Pat|Photos|<abc123@example.com>", msg)
# new-mail peek
out = subprocess.run([exe, "peek", "pop.halcyon", "995", "me@example.com", "s3cret pass", ROOT], capture_output=True, text=True, encoding="latin-1", timeout=120).stdout
check("new-mail peek: newest id and sender", "PEEK 6 uid-6-of-6|Pat|Photos" in out, next((l for l in out.splitlines() if l.startswith("PEEK")), ""))
check("nothing deleted on the server", not deleted)
for n, ok, x in checks: print(f"{n:48s} {'PASS' if ok else 'FAIL'}  {x}")
sh("ip link del htun0")
sys.exit(0 if all(ok for _, ok, _ in checks) else 1)
