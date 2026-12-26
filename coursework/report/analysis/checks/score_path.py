"""Run from the source tree. Pass the server and client paths as arguments."""
import runpy
from pathlib import Path
from tempfile import TemporaryDirectory

test = runpy.run_path("tests/integration.py")
with TemporaryDirectory() as folder:
    base = Path(folder)
    (base / "data").mkdir()
    scores = base / "data" / "session.txt"
    endpoint = "ipc://" + folder + "/match.sock"
    with test["session"](endpoint, scores, "Alice", "Bob") as (a, b):
        a.request("/stats data/session", "Некорректный логин")
        a.request("/create data/session", "корректное имя игры")
        assert not scores.exists()
        test["play"](a, b)
    assert sorted(scores.read_text().splitlines()) == ["Alice 1 0", "Bob 0 1"]
    assert [p for p in base.rglob("*") if p.is_file()] == [scores]
    with test["session"](endpoint, scores, "Alice", "Bob") as (a, b):
        a.request("/stats Alice", "победы=1, поражения=0")
        b.request("/stats Bob", "победы=0, поражения=1")
    print("PASS: /stats and /create rejected names with '/'.")
    print("PASS: only the configured data/session.txt was written. Both scores restored.")
