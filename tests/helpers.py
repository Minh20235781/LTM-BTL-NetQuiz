"""TCP protocol test helpers; no third-party packages required."""
import contextlib
import os
from pathlib import Path
import socket
import struct
import subprocess
import time

ROOT = Path(__file__).resolve().parents[1]
HEADER = struct.Struct("!2sBBIIHH")


def checksum(payload):
    padded = payload + (b"\0" if len(payload) % 2 else b"")
    value = sum(struct.unpack(f"!{len(padded) // 2}H", padded))
    while value >> 16:
        value = (value & 0xFFFF) + (value >> 16)
    return (~value) & 0xFFFF


def packet(opcode=0x60, seq=1, payload=b"test"):
    return HEADER.pack(b"TE", 1, opcode, seq, len(payload), checksum(payload), 0) + payload


def recv_exact(sock, size):
    data = b""
    while len(data) < size:
        chunk = sock.recv(size - len(data))
        if not chunk:
            raise EOFError("Truncated frame")
        data += chunk
    return data


def receive(sock):
    magic, version, opcode, seq, length, check, reserved = HEADER.unpack(recv_exact(sock, 16))
    assert magic == b"TE" and version == 1 and reserved == 0 and length <= 65536
    payload = recv_exact(sock, length)
    assert checksum(payload) == check
    return opcode, seq, payload


def connect(port):
    return socket.create_connection(("127.0.0.1", port), timeout=5)


@contextlib.contextmanager
def server(db_url=None, stderr=subprocess.DEVNULL):
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    env = os.environ.copy()
    env["SERVER_HOST"] = "127.0.0.1"
    args = [str(ROOT / "bin/exam_server")]
    if db_url is None:
        args.append("--no-db")
    else:
        env["DATABASE_URL"] = db_url
    args.append(str(port))
    process = subprocess.Popen(args, cwd=ROOT, env=env, stdout=subprocess.DEVNULL, stderr=stderr)
    try:
        deadline = time.monotonic() + 10
        while True:
            if process.poll() is not None:
                raise RuntimeError("Server exited during startup")
            try:
                with connect(port):
                    break
            except OSError:
                if time.monotonic() > deadline:
                    raise
                time.sleep(0.05)
        yield port
    finally:
        process.terminate()
        try:
            process.wait(timeout=15)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
            raise AssertionError("Server did not shut down cleanly")
