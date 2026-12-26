#!/usr/bin/env python3
"""Run the C programs against the real libzmq on a private IPC endpoint."""
import ctypes as C
import ctypes.util
import re
import subprocess
import sys
import tempfile
import time
from contextlib import contextmanager
from pathlib import Path
from statistics import median

SERVER, CLIENT = sys.argv[1:3]
lib = C.CDLL(ctypes.util.find_library("zmq") or "libzmq.so.5")
ptr, num, size = C.c_void_p, C.c_int, C.c_size_t
for name, result, args in [
    ("zmq_ctx_new", ptr, []),
    ("zmq_ctx_term", num, [ptr]),
    ("zmq_socket", ptr, [ptr, num]),
    ("zmq_close", num, [ptr]),
    ("zmq_connect", num, [ptr, C.c_char_p]),
    ("zmq_setsockopt", num, [ptr, num, ptr, size]),
    ("zmq_send", num, [ptr, ptr, size, num]),
    ("zmq_recv", num, [ptr, ptr, size, num]),
]:
    fn = getattr(lib, name)
    fn.restype, fn.argtypes = result, args

DEALER, LINGER, RCVTIMEO, SNDTIMEO, SNDMORE = 5, 17, 27, 28, 2


class Player:
    def __init__(self, ctx, endpoint, login):
        self.sock = lib.zmq_socket(ctx, DEALER)
        assert self.sock
        try:
            for key, value in [(LINGER, 0), (RCVTIMEO, 3000), (SNDTIMEO, 3000)]:
                option = num(value)
                assert lib.zmq_setsockopt(self.sock, key, C.byref(option), C.sizeof(option)) == 0
            assert lib.zmq_connect(self.sock, endpoint.encode()) == 0
            self.request("HELLO " + login, "Добро пожаловать")
        except BaseException:
            lib.zmq_close(self.sock)
            raise

    def send(self, message, flags=0):
        data = message.encode()
        assert lib.zmq_send(self.sock, data, len(data), flags) == len(data)

    def receive(self, expected):
        buf = C.create_string_buffer(16384)
        n = lib.zmq_recv(self.sock, buf, len(buf), 0)
        assert 0 <= n < len(buf), f"No valid response for {expected}"
        text = buf.raw[:n].decode()
        assert expected in text, (expected, text)
        return text

    def request(self, message, expected):
        self.send(message)
        return self.receive(expected)


@contextmanager
def session(endpoint, path, *names):
    server = subprocess.Popen([SERVER, endpoint, path], stdout=subprocess.PIPE,
                              stderr=subprocess.PIPE, text=True)
    ctx = lib.zmq_ctx_new()
    players = []
    try:
        assert "Сервер слушает" in server.stdout.readline(), server.stderr.read()
        for name in names:
            players.append(Player(ctx, endpoint, name))
        yield players
    finally:
        for player in players:
            lib.zmq_close(player.sock)
        lib.zmq_ctx_term(ctx)
        server.terminate()
        _, err = server.communicate(timeout=5)
        assert server.returncode == 0, err


def targets(message):
    own, enemy = message.split("Поле соперника:")
    assert "#" not in enemy
    rows = re.findall(r"^\s*(\d+) ([.#Xo](?: [.#Xo]){9})$", own, re.M)
    assert len(rows) == 10
    cells = [f"{chr(65+x)}{int(y)}" for y, row in rows
             for x, char in enumerate(row.split()) if char == "#"]
    assert len(cells) == 20
    return cells


def console(endpoint):
    for name, cause in [("Alice", "занят"), ("x"*25, "Логин"), ("bad login", "Логин")]:
        proc = subprocess.run([CLIENT, endpoint, name], input="", text=True,
                              capture_output=True, timeout=6)
        assert proc.returncode != 0 and cause in proc.stderr, proc
    proc = subprocess.Popen([CLIENT, endpoint], stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    try:
        proc.stdin.write("ConsoleUser\n/stats\n")
        proc.stdin.flush()
        assert "Добро пожаловать" in proc.stdout.readline()
        assert "Статистика ConsoleUser" in proc.stdout.readline()
        _, err = proc.communicate("  /quit  \n", timeout=4)
        assert proc.returncode == 0 and not err, err
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
    print("PASS: interactive login, stats, quit, busy and invalid names")


def play(a, b):
    a.request("/create game", "Ожидаем второго")
    b.request("/join absent", "не найдена")
    ships = targets(b.request("/join game", "Ход соперника"))
    targets(a.receive("Ваш ход"))
    b.request("/shot A1", "ход соперника")
    for coord in ["Z99", "A01", "A0", "J11", "J10 x", "A"]:
        a.request("/shot " + coord, "Координата")
    for i, cell in enumerate(ships):
        a.request("/shot " + cell.lower(), "попадание")
        b.receive("попадание")
        if i < 19:
            a.receive("Ваш ход")
            b.receive("Ход соперника")
            if i == 0:
                a.request("/shot " + cell, "уже стреляли")
        else:
            a.receive("Победа! Статистика сохранена")
            b.receive("Поражение. Статистика сохранена")
    a.request("/stats", "победы=1, поражения=0")
    b.request("/stats", "победы=0, поражения=1")
    print("PASS: hidden fleet, turns, invalid/repeated shots, 20 hits, win and loss")


def rooms(a, b, c, d):
    a.request("/create room", "Ожидаем второго")
    c.request("/create room", "существует")
    c.request("/create other", "Ожидаем второго")
    assert "other" in b.request("/list", "room")
    occupied = targets(b.request("/join room", "Ход соперника"))
    a.receive("Ваш ход")
    d.request("/join room", "заполнена")
    d.request("/join other", "Ход соперника")
    initial = c.receive("Ваш ход")
    miss = next(f"{x}{y}" for x in "ABCDEFGHIJ" for y in range(1, 11)
                if f"{x}{y}" not in occupied)
    a.request("/shot " + miss, "мимо")
    b.receive("мимо")
    a.receive("Ход соперника")
    b.receive("Ваш ход")
    a.request("/shot A1", "ход соперника")
    b.request("/leave", "покинута")
    a.receive("статистика не изменена")
    for cmd in ["/quit extra", "/leave extra"]:
        c.request(cmd, "не принимает")
    c.request("/quit\0", "недопустимый")
    c.request("x"*4097, "длинная")
    c.send("/quit", SNDMORE)
    c.request("extra", "одна часть")
    assert c.request("/board", "Ваш ход") == initial
    a.request("/stats Bob", "победы=0, поражения=1")
    print("PASS: two rooms, full room, miss, leave, invalid frames and arguments")


def benchmark(a):
    for count in (100, 500, 1000):
        times = []
        for _ in range(5):
            start = time.perf_counter()
            for _ in range(count):
                a.request("/stats", "победы=1, поражения=0")
            times.append((time.perf_counter() - start) * 1000)
        print(f"BENCH n={count} ms=" + ",".join(f"{x:.3f}" for x in times)
              + f" median_ms={median(times):.3f} per_request_ms={median(times)/count:.4f}")


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("Run tests with Python assertions enabled")
    with tempfile.TemporaryDirectory() as folder:
        endpoint = "ipc://" + folder + "/game.sock"
        path = Path(folder) / "scores.txt"
        with session(endpoint, path, "Alice", "Bob", "C"*24, "D") as players:
            console(endpoint)
            play(*players[:2])
            rooms(*players)
        with session(endpoint, path, "Alice", "Bob") as (a, b):
            a.request("/stats", "победы=1, поражения=0")
            b.request("/stats", "победы=0, поражения=1")
            print("PASS: both scores restored after restart")
            benchmark(a)
        path.write_text("Alice 1 0\nAlice 0 1\n")
        bad = subprocess.run([SERVER, endpoint, path], capture_output=True, text=True, timeout=3)
        assert bad.returncode != 0 and "Не удалось прочитать" in bad.stderr
        print("PASS: duplicate score entries rejected")
