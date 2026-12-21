#!/usr/bin/env python3
"""Checks Halcyon's X.509 chain verification (x509.c) with chains made by Python 'cryptography',
plus every root in Mozilla's list (certifi) through the parser and the built-in store."""
import datetime as dt, ipaddress, os, subprocess, sys, tempfile, certifi
from cryptography import x509
from cryptography.x509.oid import NameOID
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import rsa, ec, padding
BIN = os.path.join(os.path.dirname(__file__), "..", "build", "sim", "x509test")
D = tempfile.mkdtemp(); __import__("atexit").register(__import__("shutil").rmtree, D, True); N = [0]
def name(cn): return x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, cn), x509.NameAttribute(NameOID.ORGANIZATION_NAME, "Halcyon Test")])
def make(cn, key, issuer_cn, issuer_key, ca, h=hashes.SHA256(), san=None, nb=dt.datetime(2025, 1, 1), na=dt.datetime(2027, 6, 1), pss=False):
    b = (x509.CertificateBuilder().subject_name(name(cn)).issuer_name(name(issuer_cn)).public_key(key.public_key())
         .serial_number(x509.random_serial_number()).not_valid_before(nb).not_valid_after(na)
         .add_extension(x509.BasicConstraints(ca=ca, path_length=None), critical=True))
    if san: b = b.add_extension(x509.SubjectAlternativeName(san), critical=False)
    if pss: return b.sign(issuer_key, h, rsa_padding=padding.PSS(padding.MGF1(h), padding.PSS.DIGEST_LENGTH))
    return b.sign(issuer_key, h)
def save(c, tamper=False):
    N[0] += 1; p = os.path.join(D, f"c{N[0]}.der"); d = bytearray(c.public_bytes(serialization.Encoding.DER))
    if tamper: d[-5] ^= 1
    open(p, "wb").write(d); return p
def run(host, date, certs, trust=()):
    a = [BIN, host, date]
    for t in trust: a += ["-t", t]
    return subprocess.run(a + list(certs), capture_output=True, text=True).stdout.strip()
ok = fail = 0
def check(label, out, want_ok, want_text=""):
    global ok, fail
    good = out.startswith("1" if want_ok else "0") and want_text in out
    ok += good; fail += not good
    print(("PASS " if good else "FAIL ") + label + ": " + out)

root_k = rsa.generate_private_key(public_exponent=65537, key_size=2048)
int_k = ec.generate_private_key(ec.SECP384R1()); leaf_k = ec.generate_private_key(ec.SECP256R1())
san = [x509.DNSName("www.test.example"), x509.DNSName("*.wild.example"), x509.IPAddress(ipaddress.ip_address("10.9.0.1"))]
root = save(make("Test Root", root_k, "Test Root", root_k, True))
inter = save(make("Test Intermediate", int_k, "Test Root", root_k, True))
leaf = save(make("www.test.example", leaf_k, "Test Intermediate", int_k, False, hashes.SHA384(), san))
T = [root]; today = "20261217"
check("RSA root > P-384 intermediate > P-256 leaf", run("www.test.example", today, [leaf, inter], T), True, "added root")
check("hostname any case", run("WWW.Test.Example", today, [leaf, inter], T), True)
check("wrong hostname", run("evil.example", today, [leaf, inter], T), False, "different site")
check("wildcard one label", run("a.wild.example", today, [leaf, inter], T), True)
check("wildcard two labels", run("a.b.wild.example", today, [leaf, inter], T), False, "different site")
check("wildcard bare domain", run("wild.example", today, [leaf, inter], T), False, "different site")
check("IP address SAN", run("10.9.0.1", today, [leaf, inter], T), True)
check("unknown root", run("www.test.example", today, [leaf, inter]), False, "unknown issuer: Test Root")
check("missing intermediate", run("www.test.example", today, [leaf], T), False, "unknown issuer: Test Intermediate")
check("root sent by server too", run("www.test.example", today, [leaf, inter, root], T), True)
check("extra certs, other order", run("www.test.example", today, [leaf, root, inter], T), True)
check("expired", run("www.test.example", "20270602", [leaf, inter], T), False, "expired")
check("not yet valid", run("www.test.example", "20241231", [leaf, inter], T), False, "not valid yet")
check("clock not set: dates skipped", run("www.test.example", "0", [leaf, inter], T), True)
check("tampered leaf signature", run("www.test.example", today, [save(make("www.test.example", leaf_k, "Test Intermediate", int_k, False, san=san), True), inter], T), False)
other_k = ec.generate_private_key(ec.SECP384R1())
check("intermediate signed by another key", run("www.test.example", today, [leaf, save(make("Test Intermediate", int_k, "Test Root", other_k, True))], T), False)
nonca = save(make("Test Intermediate", int_k, "Test Root", root_k, False))
check("intermediate without CA flag", run("www.test.example", today, [leaf, nonca], T), False, "not a certificate authority")
expired_int = save(make("Test Intermediate", int_k, "Test Root", root_k, True, na=dt.datetime(2026, 1, 1)))
check("expired intermediate", run("www.test.example", today, [leaf, expired_int], T), False, "issuer's certificate has expired")
big_k = rsa.generate_private_key(public_exponent=65537, key_size=4096); l3 = rsa.generate_private_key(public_exponent=65537, key_size=3072)
big = save(make("Big Root", big_k, "Big Root", big_k, True))
check("RSA-4096 root, SHA-512, RSA-3072 leaf", run("www.test.example", today, [save(make("x", l3, "Big Root", big_k, False, hashes.SHA512(), san))], [big]), True)
check("RSA-PSS signature rejected", run("www.test.example", today, [save(make("x", l3, "Big Root", big_k, False, hashes.SHA256(), san, pss=True))], [big]), False, "unsupported")
selfs = save(make("www.test.example", leaf_k, "www.test.example", leaf_k, False, san=san))
check("self-signed leaf", run("www.test.example", today, [selfs]), False, "self-signed")
check("garbage", run("www.test.example", today, [__file__]), False, "can't read")

# Every Mozilla root: must parse, and (if it is in the built-in store) chain to itself.
pem = open(certifi.where(), "rb").read().split(b"-----END CERTIFICATE-----")
store, parsed, sha1 = 0, 0, 0
for blk in pem:
    if b"BEGIN" not in blk: continue
    c = x509.load_pem_x509_certificate(blk + b"-----END CERTIFICATE-----\n"); p = save(c)
    out = run("no.such.host", "0", [p]); parsed += not out.startswith("0 can't read")
    if "different site" in out: store += 1                        # signature checked against the store key
    elif "unsupported signature" in out: sha1 += 1
total = sum(1 for b in pem if b"BEGIN" in b)
good = parsed == total and store >= 60
print(("PASS " if good else "FAIL ") + f"Mozilla roots: {parsed}/{total} parsed, {store} verified against the built-in store, {sha1} use SHA-1 self-signatures")
ok += good; fail += not good
print(f"{ok}/{ok + fail} checks passed"); sys.exit(1 if fail else 0)
