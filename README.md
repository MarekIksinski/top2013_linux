# top2013_linux

Run TOP20xx-series USB chip programmers (TOP2004/2008/2011/2013/3000/3100 clones)
with the vendor **Topall** software on Linux — no Windows, no dual-boot.

```
Topall.exe (Wine, 32-bit)
   │  loads our recompiled libusb0_x86.dll (the shim)
   ▼
shim.c — implements the 10 libusb-0.1 exports Topall uses, forwards over TCP
   │  127.0.0.1:19103
   ▼
top2013d — native libusb-1.0 daemon doing the real USB I/O
   ▼
the programmer (USB 2472:0103 etc.)
```

The vendor's libusb-win32 driver cannot work under Wine (it aborts on the
unimplemented `ntoskrnl.exe.IoOpenDeviceInterfaceRegistryKey`). But Topall only
resolves ten old libusb-0.1 functions by name, so we replace that DLL with our
own and do the actual USB natively. The proprietary chip algorithms stay in the
unmodified vendor binary.

## Files

| file | what |
|---|---|
| `top2013d.c` | native daemon (libusb-1.0). Line protocol: `OPEN <vid> <pid>`, `CLAIM <n>`, `W <ep> <len> <hex>`, `R <ep> <len>`, `CLOSE`, `PING`. Set `TOPD_LOG=1` to log commands. |
| `shim.c`, `shim.def` | 32-bit Windows DLL (build with mingw) implementing `usb_init`, `usb_find_busses`, `usb_find_devices`, `usb_get_busses`, `usb_open`, `usb_close`, `usb_claim_interface`, `usb_bulk_write`, `usb_bulk_read`, `usb_strerror`. |
| `Makefile` | builds both (`make`) |

## Build

```sh
sudo apt install libusb-1.0-0-dev gcc-mingw-w64-i686
make
```

## Setup

1. **udev** (permissions), then replug:
   ```sh
   echo 'SUBSYSTEM=="usb", ATTR{idVendor}=="2472", MODE="0666", GROUP="plugdev"' \
     | sudo tee /etc/udev/rules.d/99-topall.rules
   sudo udevadm control --reload && sudo udevadm trigger
   ```
   (Adjust `idVendor` to your clone — check `lsusb`.)

2. **Topall software.** Install the vendor package into a Wine prefix.
   Version matters: the app compares the programmer's firmware ID string
   (`top2013 ver6.xx`, `top2021 ver6.72`, ...) against a hardcoded whitelist.
   If a *working* handshake still ends in "We are now loading USB driver...
   Topwin will exit", your Topall is too old for your firmware — get a newer
   Topall_ver8 (Topall 8.90, 2021, supports `top2021`; a mirror survived on the
   Wayback Machine: `web.archive.org/web/20210710003927if_/http://neohyphengeo.com/Topall8_new.rar`,
   extract with `unrar` — 7z chokes on this RAR5).

3. **Replace the vendor DLL with the shim.** Wine loads 32-bit DLLs for a
   32-bit app from `syswow64` in a 64-bit prefix — that is the copy that
   matters; `system32` and the app-dir copies are decoys:
   ```sh
   cp libusb0_x86.dll "$WINEPREFIX/drive_c/windows/syswow64/libusb0.dll"
   cp libusb0_x86.dll "$WINEPREFIX/drive_c/path/to/Topall_ver8/libusb0_x86.dll"
   ```
   (Back up the originals first.)

4. **Run:**
   ```sh
   TOPD_LOG=1 ./top2013d &        # keep it running
   cd "$WINEPREFIX/drive_c/path/to/Topall_ver8" && wine Topall.exe
   ```
   Success looks like: console prints `success: device 2472:0103 opened`,
   main window title shows the Topall version, log pane shows the firmware
   string and `Connectting…`, chip-selection dialog opens.

## Gotchas learned the hard way

- `usb_bulk_write` must return **0 on success** (libusb-0.1 semantics, not
  libusb-1.0's byte count). Returning the count makes Topall's handshake
  silently retry and give up.
- `usb_bus.devices` must sit at offset **520**, `idVendor`/`idProduct` at
  **532/534** in `usb_device` — Topall dereferences hardcoded offsets.
- The shim hardcodes the VID:PID in `usb_find_devices` (`OPEN 2472 0103`);
  change it there for a different clone.
- If the device vanishes from `lsusb` after a failed run, unplug it for a
  second. The daemon auto-detaches `cdc_acm`, no manual unbind needed.
- Silent-install flags on the vendor `Setup.exe` are rejected by its
  InstallShield packaging — run it with a display and click through.

## Handshake reference (for porting to other tools)

Via the daemon (or any libusb-1.0 code, EP 0x03 OUT / 0x81 IN):

```
write 0e 11 00 00 ; write 07 ; read 64  -> "top2021 ver6.72\0..."
```

The reply prefix selects the programmer model inside Topall; the version
after `ver` gates feature availability.

## License

MIT (see `LICENSE`). Hardware notes and the full debugging story: see the
companion case study. Topall itself is vendor software and not included.
