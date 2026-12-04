"""Host tests for serial_watch.py: no serial port and no device."""
import io
import tempfile
import unittest
from pathlib import Path

import serial_watch as sw


class FakeClock:
    def __init__(self):
        self.t = 1000.0

    def __call__(self):
        return self.t


class FakePort:
    """Returns the scripted chunks one per read; each read advances the clock."""

    def __init__(self, clock, chunks, step=0.1):
        self.clock, self.chunks, self.step = clock, list(chunks), step
        self.sent = []

    @property
    def in_waiting(self):
        return len(self.chunks[0]) if self.chunks else 0

    def read(self, _size):
        self.clock.t += self.step
        return self.chunks.pop(0) if self.chunks else b""

    def write(self, data):
        self.sent.append(data.decode().strip())


class SerialWatch(unittest.TestCase):
    def run_watch(self, chunks, **kw):
        clock, log, said = FakeClock(), io.StringIO(), []
        port = FakePort(clock, chunks)
        total = sw.watch(port, log, said.append, clock=clock, **kw)
        return port, log.getvalue(), said, total

    def test_keeps_every_line_including_split_and_unterminated(self):
        _, log, _, _ = self.run_watch(
            [b"hello wor", b"ld\r\nRTL_STOP_REQUESTED\r\nsome other chatter\r\ntail"],
            seconds=1, interval=0)
        for text in ("hello world", "RTL_STOP_REQUESTED", "some other chatter", "tail"):
            self.assertIn("\t" + text + "\n", log)

    def test_sends_only_the_status_queries(self):
        port, log, _, _ = self.run_watch([], seconds=7, interval=3)
        self.assertEqual(set(port.sent), set(sw.QUERIES))
        self.assertEqual(port.sent[:3], list(sw.QUERIES))
        self.assertEqual(len(port.sent), 9)
        self.assertIn("\t> RTL_DRIVER STATUS\n", log)

    def test_tick_runs_inside_one_log_and_can_end_it(self):
        calls = []

        def tick(record):
            calls.append(1)
            record("# note", 1.0)
            return len(calls) < 3

        lines = [b"a\nb", b"c\n", b"d\n"]
        _, log, _, _ = self.run_watch(lines, seconds=0, interval=0, tick=tick)
        self.assertEqual(len(calls), 3)
        self.assertIn("\tbc\n", log)

    def test_listen_only(self):
        port, _, _, _ = self.run_watch([], seconds=2, interval=0)
        self.assertEqual(port.sent, [])

    def test_reports_stops_state_changes_and_counter_resets(self):
        _, _, said, total = self.run_watch([
            b"RTL_DRIVER_STATUS state=STREAMING blocks=2000\n",
            b"RTL_DV_STATUS link=receiving epoch=5 blocks=1900 gaps=0 loss=0\n",
            b"RTL_STOP_REQUESTED\nRTL_WIFI_DMA free=1 largest=1\n",
            b"RTL_DRIVER_STATUS state=STARTING blocks=15\n",
            b"RTL_DV_STATUS link=stalled epoch=5 blocks=1900 gaps=0 loss=0\n",
        ], seconds=2, interval=0)
        text = "\n".join(said)
        self.assertIn("RTL_STOP_REQUESTED", text)
        self.assertIn("RTL_DRIVER_STATUS state STREAMING -> STARTING", text)
        self.assertIn("RTL_DRIVER_STATUS blocks reset 2000 -> 15", text)
        self.assertIn("RTL_DV_STATUS link receiving -> stalled", text)
        self.assertNotIn("RTL_WIFI_DMA", text)
        self.assertEqual(total, 4)

    def test_port_is_explicit_and_baseline_unit_refused(self):
        self.assertEqual(sw.check_port("COM17"), "COM17")
        for bad in ("", "COM39", "com39", "\\\\.\\COM39", " Com39 "):
            with self.assertRaises(ValueError):
                sw.check_port(bad)

    def test_log_may_not_land_in_a_repository(self):
        with self.assertRaises(ValueError):
            sw.check_output(Path(__file__).with_name("run.log"))
        with tempfile.TemporaryDirectory() as folder:
            self.assertEqual(sw.check_output(Path(folder) / "run.log").name, "run.log")


if __name__ == "__main__":
    unittest.main()
