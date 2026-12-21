#!/usr/bin/env python3
"""A stand-in for FrogFind on the TUN test network (placeholder content only):
DNS for frogfind.com -> 10.9.0.1 and a tiny HTTP server on port 80."""
import socket, socketserver, subprocess, threading, time, http.server, urllib.parse, sys
from scapy.all import DNS, DNSRR
def sh(c): subprocess.run(c, shell=True, capture_output=True)
sh("ip link del htun0"); sh("ip tuntap add dev htun0 mode tun"); sh("ip addr add 10.9.0.1/24 dev htun0"); sh("ip link set htun0 up")
PAGES = {
 "/": "<html><head><title>Mock Find</title></head><body><h1>Mock Find</h1><p>Test search page.</p>"
      "<p><a href='/?q=lakes'>Try a search</a> | <a href='/about.html'>About</a> | <a href='/old'>Old page</a></p></body></html>",
 "/about.html": "<html><head><title>About Mock</title></head><body><p>This is the about page. <a href='/'>Home</a></p></body></html>",
 "/new": "<html><head><title>New Page</title></head><body><p>You were redirected here.</p></body></html>",
}
class H(http.server.BaseHTTPRequestHandler):
    def log_message(s, *a): pass
    def do_GET(s):
        u = urllib.parse.urlparse(s.path); q = urllib.parse.parse_qs(u.query)
        if u.path == "/old": s.send_response(302); s.send_header("Location", "/new"); s.end_headers(); return
        if u.path == "/" and "q" in q:
            body = (f"<html><head><title>Results: {q['q'][0]}</title></head><body><p>Results for {q['q'][0]}:</p><ul>"
                    "<li><a href='read.php?a=http://lake.example/info'>Lake info</a></li>"
                    "<li><a href='https://secure.example/page'>Secure page</a></li></ul></body></html>")
        elif u.path == "/read.php":
            body = f"<html><head><title>Read view</title></head><body><p>Simplified copy of {q.get('a', ['?'])[0]}</p></body></html>"
        else:
            body = PAGES.get(u.path)
            if body is None: s.send_response(404); s.end_headers(); return
        b = body.encode(); s.send_response(200); s.send_header("Content-Type", "text/html"); s.send_header("Content-Length", str(len(b))); s.end_headers(); s.wfile.write(b)
socketserver.ThreadingTCPServer.allow_reuse_address = True
srv = socketserver.ThreadingTCPServer(("10.9.0.1", 80), H); threading.Thread(target=srv.serve_forever, daemon=True).start()
def dns():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("10.9.0.1", 53))
    while True:
        d, a = s.recvfrom(600); q = DNS(d)
        s.sendto(bytes(DNS(id=q.id, qr=1, rd=1, ra=1, qd=q.qd, an=[DNSRR(rrname=q.qd.qname, type="A", rdata="10.9.0.1", ttl=60)])), a)
threading.Thread(target=dns, daemon=True).start()
time.sleep(1.5); print("ready", flush=True)
subprocess.run(sys.argv[1:])
srv.shutdown(); sh("ip link del htun0")
