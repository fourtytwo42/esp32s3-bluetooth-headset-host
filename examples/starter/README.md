# Starter

The headset beeps, then repeats what you say. All of the code is in [main.c](main/main.c).

**Tried on one board with one headset**, a T10, in December 2026: pairing took 5 s, and three calls opened within 8 s each:
two with Wi-Fi and one without, at 16000 samples a second. The beep and the voice were heard. If you try it with
others, please open an issue and say how it went.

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
2. Wait up to a minute and a half. The monitor shows the search, the pairing and the call. If the search finds more than
   one device, such as a neighbour's speaker, it shows them one at a time: press for the next, and hold for 2 seconds to
   pair the one shown. Press during the search to go on with what was found so far.
3. Put the headset on once you know the beep is quiet enough. Then speak.

Press the button to hang up, and again to call. Hold it for 2 seconds to pair another headset. The board calls the saved
headset by itself after a restart, and again when the connection was lost.

To start your own project, copy this folder. The build then downloads the component, as
[main/idf_component.yml](main/idf_component.yml) says. [Connect it to your app](../../docs/your-app.md) explains what to
put in place of `sound()`.

| The monitor says | Try |
| --- | --- |
| No headset found | Start pairing mode just before you press the button. Many headsets leave it after a minute or two. |
| 1 of 2, and a name | It found several. Press until it shows yours, then hold the button for 2 seconds. You have a minute. |
| Put your headset in pairing mode, though one was saved | The key of a saved headset is sealed with `.local/private_wrap.h` in your project folder. A build from another folder, or without that file, has to pair again. |
| No call (reason 4) | The headset is off, out of range or connected to a phone. Switch off the phone's Bluetooth. |
| No call (reason 5) | It answered but refused. Hold the button and pair it again. Headsets that require Secure Connections don't work. |
| Pairing failed (reason 11) | Four headsets are saved, the most it keeps. `idf.py -p PORT erase-flash` forgets them all, then flash again. |
| Joining Wi-Fi, and nothing more | Check the name and password. The board needs a 2.4 GHz network. |
