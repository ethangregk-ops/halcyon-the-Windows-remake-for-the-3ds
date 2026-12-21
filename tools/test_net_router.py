#!/usr/bin/env python3
"""A fake home router built on scapy, used to test Halcyon's DHCP/ARP/ICMP code."""
import subprocess, sys
from scapy.all import IP, UDP, BOOTP, DHCP, ICMP, ARP, Raw
exe = sys.argv[1]
CLIENT_MAC, GW_MAC = "cc:fb:65:76:0a:f7", "a0:b1:c2:d3:e4:f5"
GW, OFFER, DNS = "192.168.1.1", "192.168.1.57", "192.168.1.1"
checks, queue, seen = [], [], {"discover": 0}
def check(name, ok): checks.append((name, bool(ok)))
def csum_ok(pkt, layer):
    good = pkt[layer].chksum; p = pkt.copy(); del p[layer].chksum
    return IP(bytes(p))[layer].chksum == good
def send(src_mac, etype, payload): queue.append(f"RX {src_mac.replace(':','')} {etype:04x} {bytes(payload).hex()}")
def opts(p): return {o[0]: o[1] for o in p[DHCP].options if isinstance(o, tuple)}
proc = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
log = []
for line in proc.stdout:
    line = line.strip()
    if line == "WAIT":
        proc.stdin.write((queue.pop(0) if queue else "NONE") + "\n"); proc.stdin.flush(); continue
    if line.startswith("LOG"): log.append(line[4:]); continue
    if line.startswith("RESULT"): result = line.split(); break
    _, dst, etype, data = line.split(); etype = int(etype, 16); raw = bytes.fromhex(data)
    if etype == 0x0806:
        a = ARP(raw)
        if a.op == 1 and a.pdst == a.psrc: check("gratuitous ARP announces the new address", a.psrc == OFFER)
        elif a.op == 1 and a.pdst == GW:
            check("ARP request for the router is well formed", dst == "ffffffffffff" and a.hwsrc == CLIENT_MAC and a.psrc == OFFER)
            send(GW_MAC, 0x0806, ARP(op=2, hwsrc=GW_MAC, psrc=GW, hwdst=CLIENT_MAC, pdst=OFFER))
            send(GW_MAC, 0x0806, ARP(op=1, hwsrc=GW_MAC, psrc=GW, hwdst="00:00:00:00:00:00", pdst=OFFER))   # ask who-has client
        elif a.op == 2:
            check("client answers ARP for its address", a.hwsrc == CLIENT_MAC and a.psrc == OFFER and a.pdst == GW)
        continue
    p = IP(raw)
    if p.haslayer(DHCP):
        o = opts(p); t = o.get("message-type")
        check(f"DHCP {t}: IP checksum valid", csum_ok(p, IP)); check(f"DHCP {t}: UDP checksum valid", csum_ok(p, UDP))
        check(f"DHCP {t}: broadcast, ports 68->67", p.dst == "255.255.255.255" and p[UDP].sport == 68 and p[UDP].dport == 67 and dst == "ffffffffffff")
        check(f"DHCP {t}: chaddr and client id", p[BOOTP].chaddr[:6] == bytes.fromhex(CLIENT_MAC.replace(':', '')) and o.get("client_id", b"")[1:] == bytes.fromhex(CLIENT_MAC.replace(':', '')))
        if t == 1:
            seen["discover"] += 1
            if seen["discover"] == 1: continue                     # drop the first discover: the client must retry
            check("DHCP discover retried after silence", True)
            offer = IP(src=GW, dst="255.255.255.255")/UDP(sport=67, dport=68)/BOOTP(op=2, xid=p[BOOTP].xid, yiaddr=OFFER, siaddr=GW, chaddr=p[BOOTP].chaddr)/DHCP(
                options=[("message-type", "offer"), ("server_id", GW), ("subnet_mask", "255.255.255.0"), ("router", GW), ("name_server", DNS), ("lease_time", 86400), "end"])
            send(GW_MAC, 0x0800, offer)
        elif t == 3:
            check("DHCP request asks for the offered address", o.get("requested_addr") == OFFER and o.get("server_id") == GW)
            ack = IP(src=GW, dst="255.255.255.255")/UDP(sport=67, dport=68)/BOOTP(op=2, xid=p[BOOTP].xid, yiaddr=OFFER, siaddr=GW, chaddr=p[BOOTP].chaddr)/DHCP(
                options=[("message-type", "ack"), ("server_id", GW), ("subnet_mask", "255.255.255.0"), ("router", GW), ("name_server", DNS), ("lease_time", 86400), "end"])
            send(GW_MAC, 0x0800, ack)
    elif p.haslayer(ICMP) and p[ICMP].type == 8:
        check(f"ping {p[ICMP].seq}: checksums valid, sent to router MAC", csum_ok(p, IP) and csum_ok(p, ICMP) and dst == GW_MAC.replace(':', '') and p.src == OFFER)
        send(GW_MAC, 0x0800, IP(src=GW, dst=OFFER)/ICMP(type=0, id=p[ICMP].id, seq=p[ICMP].seq)/Raw(bytes(p[ICMP].payload)))
proc.wait()
check("client configured with the offered address", result[1] == "1" and result[2] == OFFER)
check("4 of 4 pings answered", result[3] == "4")
for l in log: print("   ", l)
for n, ok in checks: print(f"{n:50s} {'PASS' if ok else 'FAIL'}")
sys.exit(0 if all(ok for _, ok in checks) else 1)
