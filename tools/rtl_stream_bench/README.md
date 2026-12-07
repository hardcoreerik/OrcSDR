# Sustained single-receiver stream bench (receive only)

An ESP-IDF app that reads one RTL-SDR through `esp_rtl_sdr_read_ex` and reports throughput, driver loss counters and idle
CPU time, plus `run.py`, which drives it over serial. Because this benchmark uses the default partition table while
OrcSDR uses a custom `partitions.csv`, a full benchmark flash replaces the partition table as well as the application.
Back up the bootloader (`0x2000`), partition table (`0x8000`), and application (`0x10000`) before flashing, and restore
all three regions to return the board to OrcSDR.

    $env:ESP_RTL_SDR_DIR = '<driver checkout>'
    idf.py -C tools/rtl_stream_bench -B <build dir> -D IDF_TARGET=esp32p4 build
    idf.py -C tools/rtl_stream_bench -B <build dir> -p <port> flash
    python tools/rtl_stream_bench/run.py --port <port> --seconds 60 240000:32768:3 2560000:16384:6

Logs are written to the current directory. The counters are what the host observed; they cannot prove that no sample was
lost between the tuner and the host.
