"""Runs rtl_stream_bench on one flashed board: one configuration per reset. Logs go to the current directory.
usage: python run.py --port COM17 --seconds 60 240000:32768:3 2560000:16384:6"""
import argparse, time
import serial


def open_port(name):
    """Opens the port, waiting if another program has it. It is held for all runs, so nothing can take it in between."""
    port = serial.Serial(port=None, baudrate=115200, timeout=0.2, write_timeout=3)
    port.dtr = False
    port.rts = False
    port.port = name
    end = time.monotonic() + 600
    while True:
        try:
            port.open()
            return port
        except serial.SerialException:
            if time.monotonic() > end:
                raise
            time.sleep(1.0)


def run(port, rate, size, count, seconds):
    name = f"stream-{rate}-{size}x{count}-{seconds}s-{time.strftime('%Y%m%d-%H%M%S')}.log"
    with open(name, "xb") as log:
        seen = b""

        def pump(limit, until):
            nonlocal seen
            end = time.monotonic() + limit
            while time.monotonic() < end:
                data = port.read(max(1, port.in_waiting))
                if data:
                    log.write(data); log.flush(); seen += data
                    if until in seen:
                        return True
            return False

        port.rts = True; port.dtr = port.dtr; time.sleep(0.2); port.rts = False; port.dtr = port.dtr   # reset the board
        for _ in range(12):
            pump(1.0, b"never"); seen = b""
            port.write(b"PING" + bytes([10]))
            if pump(1.5, b"STREAM PONG"):
                break
        else:
            print(name, "NO ANSWER"); return False
        seen = b""
        port.write(f"STREAM {rate} {size} {count} {seconds}".encode() + bytes([10]))
        done = pump(seconds + 40, b"STREAM DONE")
        pump(0.5, b"never")
    lines = [l for l in seen.decode("utf-8", "replace").splitlines() if l.startswith(("STREAM END", "STREAM ERROR"))]
    has_end = any(l.startswith("STREAM END") for l in lines)
    has_error = any(l.startswith("STREAM ERROR") for l in lines)
    ok = done and has_end and not has_error
    status = "ok" if ok else ("ERROR" if has_error else ("TIMEOUT" if not done else "INCOMPLETE"))
    print(name, status, *lines[-2:], flush=True)
    return ok


p = argparse.ArgumentParser(description=__doc__)
p.add_argument("--port", required=True)
p.add_argument("--seconds", type=int, default=60)
p.add_argument("configs", nargs="+", help="rate:transfer_bytes:transfer_count")
a = p.parse_args()
board = open_port(a.port)
all_ok = True
try:
    for c in a.configs:
        try:
            if not run(board, *(int(x) for x in c.split(":")), a.seconds):
                all_ok = False
        except serial.SerialException as e:     # the failed run keeps its log; carry on with a reopened port
            print(c, "FAILED port lost:", e, flush=True)
            all_ok = False
            board.close()
            time.sleep(3.0)
            board = open_port(a.port)
finally:
    board.close()
if not all_ok:
    raise SystemExit(1)
