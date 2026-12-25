from concurrent.futures import ThreadPoolExecutor
import socket
import struct
import time
from helpers import connect, packet, receive, server


def ping(port, seq):
    with connect(port) as sock:
        payload = f"client-{seq}".encode()
        sock.sendall(packet(seq=seq, payload=payload))
        assert receive(sock) == (0x61, seq, payload)


def main():
    with server() as port:
        with connect(port) as sock:
            for byte in packet(seq=11, payload=b"fragmented"):
                sock.sendall(bytes([byte]))
            assert receive(sock) == (0x61, 11, b"fragmented")
            sock.sendall(packet(seq=12) + packet(seq=13))
            assert receive(sock) == (0x61, 12, b"test")
            assert receive(sock) == (0x61, 13, b"test")
            # Zero-length payload followed by max 64 KiB payload (coalesced).
            maximum = bytes(range(256)) * 256
            sock.sendall(packet(seq=140, payload=b"") + packet(seq=14, payload=maximum))
            assert receive(sock) == (0x61, 140, b"")
            assert receive(sock) == (0x61, 14, maximum)
            # Burst of 100 coalesced frames exceeding a static 131 KiB tx buffer if payloads are large.
            burst_payload = b"B" * 2048
            sock.sendall(b"".join(packet(seq=200 + i, payload=burst_payload) for i in range(100)))
            for i in range(100):
                assert receive(sock) == (0x61, 200 + i, burst_payload)
            sock.sendall(packet(opcode=0x70, seq=15))
            assert receive(sock) == (0xFF, 15, b"PERMISSION_DENIED")
            sock.sendall(packet(opcode=0x08, seq=16))
            assert receive(sock) == (0xFF, 16, b"PERMISSION_DENIED")
            for op_code, seq_n in ((0x30, 20), (0x20, 21), (0x22, 22), (0x42, 23)):
                sock.sendall(packet(opcode=op_code, seq=seq_n))
                assert receive(sock) == (0xFF, seq_n, b"PERMISSION_DENIED")
            sock.sendall(packet(opcode=0x01, seq=17, payload=b"u|pass|name"))
            assert receive(sock) == (0xFF, 17, b"DB_DISABLED")
            sock.sendall(packet(opcode=0x03, seq=18, payload=b"u|pass"))
            assert receive(sock) == (0xFF, 18, b"DB_DISABLED")
            sock.sendall(packet(opcode=0x06, seq=19, payload=b"tok|1"))
            assert receive(sock) == (0xFF, 19, b"INVALID_PAYLOAD")
            sock.sendall(packet(opcode=0x06, seq=24, payload=b"0123456789abcdef0123456789abcdef|1"))
            assert receive(sock) == (0xFF, 24, b"DB_DISABLED")
        # One incomplete frame must not block other connections.
        with connect(port) as slow:
            slow.sendall(b"T")
            with ThreadPoolExecutor(max_workers=10) as pool:
                list(pool.map(lambda seq: ping(port, seq), range(30)))
        invalid_frames = [
            b"XX" + packet()[2:],
            packet()[:2] + b"\x02" + packet()[3:],
            packet()[:8] + struct.pack("!I", 65537) + packet()[12:16],
            packet()[:-1] + b"!",
        ]
        for bad in invalid_frames:
            with connect(port) as sock:
                sock.sendall(bad)
                try:
                    assert sock.recv(1) == b""
                except ConnectionResetError:
                    pass
            ping(port, 99)
    # DB workers attempt a deliberately unavailable local port; TCP stays alive.
    with socket.socket() as unused:
        unused.bind(("127.0.0.1", 0))
        db_port = unused.getsockname()[1]
        with server(f"postgresql://127.0.0.1:{db_port}/netquiz?connect_timeout=1") as port:
            with connect(port) as sock:
                for seq in range(1, 9):
                    sock.sendall(packet(seq=seq, payload=b"DB"))
                for seq in range(100, 105):
                    ping(port, seq)
                results = sorted(receive(sock) for _ in range(8))
                assert results == [(0xFF, seq, b"DB_ERROR") for seq in range(1, 9)]
            # Regression P1: disconnect immediately while DB job is in flight; server must stay healthy.
            for seq in range(1, 20):
                with connect(port) as drop_sock:
                    drop_sock.sendall(packet(seq=seq, payload=b"DB"))
            ping(port, 200)
    print("Network tests passed: fragmentation, coalescing, max payload, invalid frames, 30 clients, RBAC denial, DB failure isolation.")


if __name__ == "__main__":
    main()
