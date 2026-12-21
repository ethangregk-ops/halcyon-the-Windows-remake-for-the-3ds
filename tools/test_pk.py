#!/usr/bin/env python3
"""Checks Halcyon's SHA-384/512, RSA and ECDSA verification against Python's 'cryptography'."""
import hashlib, os, subprocess, sys
from cryptography.hazmat.primitives.asymmetric import rsa, ec, padding, utils
from cryptography.hazmat.primitives import hashes
exe = sys.argv[1]
proc = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
def ask(line): proc.stdin.write(line + "\n"); proc.stdin.flush(); return proc.stdout.readline().strip()
checks = []
def check(n, ok): checks.append((n, ok))
for msg in (b"", b"abc", os.urandom(111), os.urandom(112), os.urandom(1000)):
    check(f"SHA-512 ({len(msg)} bytes)", ask(f"hash 4 {msg.hex()}") == hashlib.sha512(msg).hexdigest())
    check(f"SHA-384 ({len(msg)} bytes)", ask(f"hash 3 {msg.hex()}") == hashlib.sha384(msg).hexdigest())
H = {2: hashes.SHA256(), 3: hashes.SHA384(), 4: hashes.SHA512()}
HL = {2: hashlib.sha256, 3: hashlib.sha384, 4: hashlib.sha512}
for bits in (2048, 3072, 4096):
    k = rsa.generate_private_key(public_exponent=65537, key_size=bits); pub = k.public_key().public_numbers()
    mod = pub.n.to_bytes(bits // 8, "big"); ex = pub.e.to_bytes(3, "big")
    for h in (2, 3, 4):
        msg = os.urandom(64); sig = k.sign(msg, padding.PKCS1v15(), H[h]); dg = HL[h](msg).hexdigest()
        check(f"RSA-{bits} {H[h].name} valid", ask(f"rsa {mod.hex()} {ex.hex()} {h} {dg} {sig.hex()}") == "1")
        bad = bytearray(sig); bad[-1] ^= 1
        check(f"RSA-{bits} {H[h].name} tampered sig rejected", ask(f"rsa {mod.hex()} {ex.hex()} {h} {dg} {bytes(bad).hex()}") == "0")
        check(f"RSA-{bits} {H[h].name} wrong digest rejected", ask(f"rsa {mod.hex()} {ex.hex()} {h} {HL[h](b'x').hexdigest()} {sig.hex()}") == "0")
for curve, cv, hs in ((ec.SECP256R1(), 256, (2, 3)), (ec.SECP384R1(), 384, (2, 3, 4))):
    for trial in range(3):
        k = ec.generate_private_key(curve); pt = k.public_key().public_bytes(encoding=__import__("cryptography.hazmat.primitives.serialization", fromlist=["Encoding"]).Encoding.X962,
                                                                          format=__import__("cryptography.hazmat.primitives.serialization", fromlist=["PublicFormat"]).PublicFormat.UncompressedPoint)
        for h in hs:
            msg = os.urandom(50); sig = k.sign(msg, ec.ECDSA(H[h])); dg = HL[h](msg).hexdigest()
            check(f"ECDSA P-{cv} {H[h].name} #{trial} valid", ask(f"ec {cv} {pt.hex()} {dg} {sig.hex()}") == "1")
            check(f"ECDSA P-{cv} {H[h].name} #{trial} wrong digest", ask(f"ec {cv} {pt.hex()} {HL[h](b'y').hexdigest()} {sig.hex()}") == "0")
        other = ec.generate_private_key(curve); sig = other.sign(b"z", ec.ECDSA(hashes.SHA256()))
        check(f"ECDSA P-{cv} #{trial} other key rejected", ask(f"ec {cv} {pt.hex()} {hashlib.sha256(b'z').hexdigest()} {sig.hex()}") == "0")
for bits in (2048, 3072, 4096, 2049):
    k = rsa.generate_private_key(public_exponent=65537, key_size=bits); pub = k.public_key().public_numbers()
    mod = pub.n.to_bytes((bits + 7) // 8, "big"); ex = pub.e.to_bytes(3, "big")
    for h in (2, 3, 4):
        msg = os.urandom(64); dg = HL[h](msg).hexdigest()
        sig = k.sign(msg, padding.PSS(mgf=padding.MGF1(H[h]), salt_length=H[h].digest_size), H[h])
        check(f"RSA-PSS-{bits} {H[h].name} valid", ask(f"pss {mod.hex()} {ex.hex()} {h} {dg} {sig.hex()}") == "1")
        bad = bytearray(sig); bad[5] ^= 1
        check(f"RSA-PSS-{bits} {H[h].name} tampered", ask(f"pss {mod.hex()} {ex.hex()} {h} {dg} {bytes(bad).hex()}") == "0")
        check(f"RSA-PSS-{bits} {H[h].name} wrong digest", ask(f"pss {mod.hex()} {ex.hex()} {h} {HL[h](b'q').hexdigest()} {sig.hex()}") == "0")
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat
for curve, cv in ((ec.SECP256R1(), 256), (ec.SECP384R1(), 384)):
    order = curve.key_size and {256: 0xffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551, 384: 0xffffffffffffffffffffffffffffffffffffffffffffffffc7634d81f4372ddf581a0db248b0a77aecec196accc52973}[cv]
    for trial in range(4):
        priv = int.from_bytes(os.urandom(cv // 8), "big") % (order - 1) + 1
        mine = ec.derive_private_key(priv, curve); peer = ec.generate_private_key(curve)
        pp = peer.public_key().public_bytes(Encoding.X962, PublicFormat.UncompressedPoint)
        got = ask(f"kx {cv} {priv.to_bytes(cv // 8, 'big').hex()} {pp.hex()}").split()
        check(f"ECDH P-{cv} #{trial} public point", got[0] == mine.public_key().public_bytes(Encoding.X962, PublicFormat.UncompressedPoint).hex())
        check(f"ECDH P-{cv} #{trial} shared secret", got[1] == mine.exchange(ec.ECDH(), peer.public_key()).hex())
    bad = bytearray(pp); bad[-1] ^= 1
    got = ask(f"kx {cv} {(5).to_bytes(cv // 8, 'big').hex()} {bytes(bad).hex()}").split()
    check(f"ECDH P-{cv} point off the curve rejected", got[-1] == "0")
proc.stdin.close(); proc.wait()
bad = [n for n, ok in checks if not ok]
print(f"{len(checks) - len(bad)}/{len(checks)} checks passed")
for n in bad: print("FAIL", n)
sys.exit(1 if bad else 0)
