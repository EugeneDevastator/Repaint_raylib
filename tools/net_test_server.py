#!/usr/bin/env python3
"""
net_test_server.py - minimal relay server for RePaint's network_pass branch.

Implements the binary protocol in include/net_protocol.h:

    packet := header payload
    header := hid(u8) size(u32 big-endian)      (NET_HEADER_SIZE = 5)

Client -> server:
    sdAuth     (16)  aType(u8) protoVer(u8) str(uname) str(upass)
    sdSegment  (2)   opaque SegmentData payload
    sdAction   (1)   opaque dAction payload
    sdLAction  (4)   opaque dLAction payload

Server -> client:
    sdLoginS   (9)   str(name)
    sdUserAdded(10)  str(name)
    sdUserDel  (11)  str(name)
    sdUserStat (12)  ustate(u8) str(name)
    sdFAIL     (29)  (no payload)

sdLAction is relayed with the sender name prefixed, because the client
parser expects: str(sender) + dLAction payload.

Run:
    python tools/net_test_server.py --port 33789
"""

import argparse
import os
import socket
import struct
import threading
import time

# ── protocol constants (mirror include/net_protocol.h) ─────────────────────
NET_HEADER_SIZE = 5
NET_PROTO_VER = 3

sdAction, sdSegment, sdLAction = 1, 2, 4
sdLoginS, sdUserAdded, sdUserDel, sdUserStat = 9, 10, 11, 12
sdAuth, sdFAIL = 16, 29

MAX_PAYLOAD = 1 << 20  # 1 MiB hard cap


def recv_exact(sock, n):
    buf = bytearray(n)
    view = memoryview(buf)
    got = 0
    while got < n:
        r = sock.recv_into(view[got:], n - got)
        if r == 0:
            return None
        got += r
    return bytes(buf)


def encode_str(text):
    raw = text.encode("utf-8", "replace")[:65535]
    return struct.pack(">H", len(raw)) + raw


def decode_str(payload, off=0):
    if len(payload) < off + 2:
        return "", len(payload)
    n = struct.unpack_from(">H", payload, off)[0]
    off += 2
    if off + n > len(payload):
        n = len(payload) - off
    return payload[off:off + n].decode("utf-8", "replace"), off + n


class Client:
    def __init__(self, sock, addr, cid):
        self.sock = sock
        self.addr = addr
        self.cid = cid
        self.name = None
        self.alive = True
        self.send_lock = threading.Lock()

    def send(self, hid, payload=b""):
        if not self.alive:
            return False
        header = struct.pack(">BI", hid, len(payload))
        try:
            with self.send_lock:
                self.sock.sendall(header + payload)
            return True
        except OSError:
            self.alive = False
            return False

    def close(self):
        self.alive = False
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        try:
            self.sock.close()
        except OSError:
            pass


class RelayServer:
    def __init__(self, host, port, proto_ver, verbose):
        self.host = host
        self.port = port
        self.proto_ver = proto_ver
        self.verbose = verbose
        self.lock = threading.Lock()
        self.clients = []
        self.next_cid = 1
        self.total_packets = 0
        self.total_bytes = 0
        self.started = time.time()

    def log(self, msg):
        if self.verbose:
            print(f"[server] {msg}", flush=True)

    def unique_name(self, wanted):
        with self.lock:
            names = {c.name for c in self.clients if c.name}
        if wanted not in names:
            return wanted
        i = 2
        while f"{wanted}#{i}" in names:
            i += 1
        return f"{wanted}#{i}"

    def broadcast(self, sender, hid, payload):
        with self.lock:
            targets = [c for c in self.clients if c is not sender and c.alive]
        for c in targets:
            c.send(hid, payload)

    def handle_auth(self, client, payload):
        if len(payload) < 2:
            self.log(f"client {client.cid}: short auth")
            client.send(sdFAIL)
            return False

        a_type = payload[0]
        proto = payload[1]
        name, off = decode_str(payload, 2)
        passwd, _ = decode_str(payload, off)
        self.log(f"client {client.cid}: auth type={a_type} proto={proto} "
                 f"user={name!r} passlen={len(passwd)}")

        if proto != self.proto_ver:
            self.log(f"client {client.cid}: rejected proto {proto} != {self.proto_ver}")
            client.send(sdFAIL)
            return False

        name = self.unique_name(name or f"User{client.cid}")
        client.name = name

        with self.lock:
            existing = [c for c in self.clients if c is not client and c.name and c.alive]

        # Tell the newcomer who is already here (including itself first).
        client.send(sdLoginS, encode_str(name))
        for c in existing:
            client.send(sdUserAdded, encode_str(c.name))

        # Tell everyone else that a new user joined.
        self.broadcast(client, sdUserAdded, encode_str(name))
        self.log(f"client {client.cid}: joined as {name!r} "
                 f"({len(existing)} peer(s) present)")
        return True

    def handle_packet(self, client, hid, payload):
        self.total_packets += 1
        self.total_bytes += len(payload)

        if hid == sdAuth:
            return self.handle_auth(client, payload)

        if hid == sdSegment:
            self.broadcast(client, sdSegment, payload)
            self.log(f"client {client.cid}: relay segment {len(payload)}B "
                     f"-> peers")
            return True

        if hid == sdAction:
            self.broadcast(client, sdAction, payload)
            self.log(f"client {client.cid}: relay action {len(payload)}B")
            return True

        if hid == sdLAction:
            prefixed = encode_str(client.name or "?") + payload
            self.broadcast(client, sdLAction, prefixed)
            self.log(f"client {client.cid}: relay layer-action {len(payload)}B")
            return True

        self.log(f"client {client.cid}: ignoring hid={hid} ({len(payload)}B)")
        return True

    def client_loop(self, client):
        try:
            while client.alive:
                header = recv_exact(client.sock, NET_HEADER_SIZE)
                if header is None:
                    break
                hid, size = struct.unpack(">BI", header)
                if size > MAX_PAYLOAD:
                    self.log(f"client {client.cid}: oversized payload {size}")
                    break
                payload = b""
                if size:
                    payload = recv_exact(client.sock, size)
                    if payload is None:
                        break
                if not self.handle_packet(client, hid, payload):
                    break
        except OSError as exc:
            self.log(f"client {client.cid}: socket error {exc}")
        finally:
            with self.lock:
                if client in self.clients:
                    self.clients.remove(client)
                gone_name = client.name
            client.close()
            if gone_name:
                self.broadcast(client, sdUserDel, encode_str(gone_name))
                self.log(f"client {client.cid}: left ({gone_name!r})")

    def serve_forever(self):
        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        # Windows SO_REUSEADDR lets a second server silently hijack a port
        # that is already being served. Prefer exclusive binding there.
        if os.name == "nt":
            listener.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        else:
            listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        listener.bind((self.host, self.port))
        listener.listen(16)
        print(f"[server] listening on {self.host}:{self.port} "
              f"(protocol v{self.proto_ver})", flush=True)

        try:
            while True:
                sock, addr = listener.accept()
                sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                with self.lock:
                    client = Client(sock, addr, self.next_cid)
                    self.next_cid += 1
                    self.clients.append(client)
                self.log(f"client {client.cid}: connected from {addr[0]}:{addr[1]}")
                threading.Thread(target=self.client_loop, args=(client,),
                                 daemon=True).start()
        except KeyboardInterrupt:
            print("\n[server] shutting down", flush=True)
        finally:
            with self.lock:
                clients = list(self.clients)
            for c in clients:
                c.close()
            listener.close()
            elapsed = max(1e-6, time.time() - self.started)
            print(f"[server] {self.total_packets} packets, "
                  f"{self.total_bytes} payload bytes, {elapsed:.1f}s", flush=True)


def main():
    ap = argparse.ArgumentParser(description="RePaint network relay server")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=33789)
    ap.add_argument("--proto", type=int, default=NET_PROTO_VER,
                    help="accepted NET_PROTO_VER (default: %(default)s)")
    ap.add_argument("--quiet", action="store_true")
    args = ap.parse_args()

    RelayServer(args.host, args.port, args.proto, not args.quiet).serve_forever()


if __name__ == "__main__":
    main()
