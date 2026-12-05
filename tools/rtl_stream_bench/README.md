# Sustained single-receiver stream bench (receive only)

An ESP-IDF app that reads one RTL-SDR through `esp_rtl_sdr_read_ex` and reports throughput, driver loss counters and idle
CPU time, plus `run.py`, which drives it over serial. It replaces the board's application: back up the flash first and
flash the application again afterwards.

    $env:ESP_RTL_SDR_DIR = '<driver checkout>'
    idf.py -C tools/rtl_stream_bench -B <build dir> -D IDF_TARGET=esp32p4 build
    python tools/rtl_stream_bench/run.py --port <port> --seconds 60 240000:32768:3 2560000:16384:6

Logs are written to the current directory. The counters are what the host observed; they cannot prove that no sample was
lost between the tuner and the host.
