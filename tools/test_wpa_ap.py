#!/usr/bin/env python3
"""A fake WPA2 access point (independent implementation: hashlib/hmac and the
`cryptography` package's AES key wrap) used to test Halcyon's supplicant."""
import hashlib, hmac, os, struct, subprocess, sys
from cryptography.hazmat.primitives.keywrap import aes_key_wrap
exe = sys.argv[1]
PASS, SSID = "correct horse battery", "Halcyon Test AP"
own, ap = bytes.fromhex("ccfb65760af7"), bytes.fromhex("a0b1c2d3e4f5")
anonce, snonce = os.urandom(32), os.urandom(32)
gtk, rsc = os.urandom(16), bytes.fromhex("0700000000000000")
pmk = hashlib.pbkdf2_hmac("sha1", PASS.encode(), SSID.encode(), 4096, 32)
def prf(k, label, data, n):
    out, i = b"", 0
    while len(out) < n: out += hmac.new(k, label + b"\0" + data + bytes([i]), hashlib.sha1).digest(); i += 1
    return out[:n]
d = min(own, ap) + max(own, ap) + min(anonce, snonce) + max(anonce, snonce)
ptk = prf(pmk, b"Pairwise key expansion", d, 48); kck, kek, tk = ptk[:16], ptk[16:32], ptk[32:48]
def eapol(info, replay, nonce, kd=b"", rsc8=bytes(8), with_mic=None):
    body = struct.pack(">BHH", 2, info, 16) + replay + nonce + bytes(16) + rsc8 + bytes(8) + bytes(16) + struct.pack(">H", len(kd)) + kd
    f = bytearray(struct.pack(">BBH", 2, 3, len(body)) + body)
    if with_mic: f[81:97] = hmac.new(with_mic, bytes(f), hashlib.sha1).digest()[:16]
    return bytes(f)
def mic_valid(f):
    g = bytearray(f); m = bytes(g[81:97]); g[81:97] = bytes(16)
    return hmac.compare_digest(m, hmac.new(kck, bytes(g), hashlib.sha1).digest()[:16])
replay1 = struct.pack(">Q", 1)
msg1 = eapol(0x008A, replay1, anonce)
r = subprocess.run([exe, PASS, SSID, own.hex(), ap.hex(), snonce.hex(), msg1.hex()], capture_output=True, text=True).stdout
kv = dict(l.split("=", 1) for l in r.split())
msg2 = bytes.fromhex(kv["msg2"]); results = []
results.append(("msg1 accepted (returns 1)", kv["r1"] == "1"))
results.append(("msg2 key info 0x010A", msg2[5:7] == b"\x01\x0a"))
results.append(("msg2 echoes replay counter", msg2[9:17] == replay1))
results.append(("msg2 carries SNonce", msg2[17:49] == snonce))
results.append(("msg2 MIC valid (same PMK/PTK)", mic_valid(msg2)))
rsn = msg2[99:]; results.append(("msg2 RSN IE (CCMP/PSK)", rsn[:2] == b"\x30\x14" and rsn[13] == 4 and rsn[19] == 2))
kde = b"\xdd" + bytes([6 + len(gtk)]) + b"\x00\x0f\xac\x01" + bytes([1, 0]) + gtk + rsn[:0]
kd = bytes(rsn[:22]) + kde; kd += b"\xdd" + bytes((-(len(kd) + 1)) % 8) if len(kd) % 8 else b""
wrapped = aes_key_wrap(kek, kd)
replay3 = struct.pack(">Q", 2)
msg3 = eapol(0x13CA, replay3, anonce, wrapped, rsc, with_mic=kck)
r = subprocess.run([exe, PASS, SSID, own.hex(), ap.hex(), snonce.hex(), msg1.hex(), msg3.hex()], capture_output=True, text=True).stdout
kv = dict(l.split("=", 1) for l in r.split())
results.append(("msg3 accepted (returns 2)", kv.get("r3") == "2"))
if kv.get("r3") == "2":
    msg4 = bytes.fromhex(kv["msg4"])
    results.append(("msg4 key info 0x030A", msg4[5:7] == b"\x03\x0a"))
    results.append(("msg4 MIC valid", mic_valid(msg4)))
    results.append(("TK matches AP", bytes.fromhex(kv["tk"]) == tk))
    results.append(("GTK unwrapped correctly", bytes.fromhex(kv["gtk"]) == gtk))
    results.append(("GTK index 1, RSC copied", kv["gtkidx"] == "1" and bytes.fromhex(kv["rsc"]) == rsc))
# the saved form: the 64-hex-digit key instead of the password (both message 2 and the full handshake)
r = subprocess.run([exe, pmk.hex(), SSID, own.hex(), ap.hex(), snonce.hex(), msg1.hex(), msg3.hex()], capture_output=True, text=True).stdout
kv = dict(l.split("=", 1) for l in r.split())
results.append(("saved hex key: msg2 MIC valid", mic_valid(bytes.fromhex(kv["msg2"]))))
results.append(("saved hex key: handshake completes", kv.get("r3") == "2" and bytes.fromhex(kv.get("tk", "00")) == tk))
r = subprocess.run([exe, pmk.hex().upper(), SSID, own.hex(), ap.hex(), snonce.hex(), msg1.hex()], capture_output=True, text=True).stdout
kv = dict(l.split("=", 1) for l in r.split())
results.append(("saved hex key, upper case", mic_valid(bytes.fromhex(kv["msg2"]))))
# wrong password: the AP must reject message 2
r = subprocess.run([exe, "wrong password", SSID, own.hex(), ap.hex(), snonce.hex(), msg1.hex()], capture_output=True, text=True).stdout
kv = dict(l.split("=", 1) for l in r.split())
results.append(("wrong password -> MIC rejected", not mic_valid(bytes.fromhex(kv["msg2"]))))
for name, ok in results: print(f"{name:34s} {'PASS' if ok else 'FAIL'}")
sys.exit(0 if all(ok for _, ok in results) else 1)
