# Source and license notices

This experimental application and its changes are distributed under
AGPL-3.0-or-later. See [LICENSE](LICENSE) and individual file headers.

The baseband, SDK support, console and software radio come from
[esp32s3-classic-bt at 74aadb3](https://github.com/yu1745/esp32s3-classic-bt/tree/74aadb3938120017b07fa8630664fa48ef27ea7b).
That work adapted [NoModem at c47d28d](https://github.com/jonathanmuller/NoModem/tree/c47d28d62d4e1b0a96826e987c8fd857d81acecb).
This adaptation replaces the serial peripheral example with a headset
central, adds pairing, control and voice experiments and changes the
radio layout to one half-duplex bank. The console, build and hardware
defaults were adapted for the standalone example on 2026-12-23.

The radio driver retains its GPL-3.0-or-later notices. It builds on
[ESPARGOS/esp-sdr](https://github.com/ESPARGOS/esp-sdr) via
[esp-sdr-zephyr](https://github.com/cyber-murmel/esp-sdr-zephyr).
The tuning tables retain their [upstream attribution](components/esp_sdr/third_party/esp-sdr/UPSTREAM.txt)
and [GPL-3.0 license](components/esp_sdr/third_party/esp-sdr/LICENSE).

ESP-IDF and its TinyCrypt sources are supplied separately by the build
environment. The host tests include public
[Bluetooth SIG sample data](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-62/out/en/br-edr-controller/sample-data.html).
