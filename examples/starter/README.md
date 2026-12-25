# Starter

The headset beeps, then repeats what you say. All of the code is in [main.c](main/main.c).

**Not yet tried on a board.** This example compiles, here and as a separate project. The headset component has made calls
on real hardware, but in another application. If you try the starter, please open an issue and say how it went.

You need a dual-core ESP32-S3 board with at least 4 MB of flash, ESP-IDF release/v6.1 and a Bluetooth headset with a
microphone. **Flashing replaces the bootloader, partition table and application of the board.** Use a spare one, or back
it up first.

```sh
idf.py menuconfig      # Headset starter: your Wi-Fi network, and the button if it isn't BOOT
idf.py -p PORT flash monitor
```

Without a Wi-Fi network the board makes the call without Wi-Fi. The password is stored unencrypted in `sdkconfig` and on
the board, so don't share either.

1. Put the headset in pairing mode and press the button.
2. Wait up to a minute and a half. The monitor shows the search, the pairing and the call.
3. Put the headset on once you know the beep is quiet enough. Then speak.

Press the button to hang up, and again to call. Hold it for 2 seconds to pair another headset. The board calls the saved
headset by itself after a restart, and again when the connection was lost.

To start your own project, copy this folder. The build then downloads the component, as
[main/idf_component.yml](main/idf_component.yml) says. [Connect it to your app](../../docs/your-app.md) explains what to
put in place of `sound()`.

| The monitor says | Try |
| --- | --- |
| No headset found | Start pairing mode just before you press the button. Many headsets leave it after a minute or two. |
| More than one | Switch off other headsets and speakers that are in pairing mode. |
| No call (reason 4) | The headset is off, out of range or connected to a phone. Switch off the phone's Bluetooth. |
| No call (reason 5) | It answered but refused. Hold the button and pair it again. Headsets that require Secure Connections don't work. |
| Pairing failed (reason 11) | Four headsets are saved, the most it keeps. `idf.py -p PORT erase-flash` forgets them all, then flash again. |
| Joining Wi-Fi, and nothing more | Check the name and password. The board needs a 2.4 GHz network. |
