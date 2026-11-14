# Making a TOP2013 Chip Programmer Work on Linux

A case study: from a boxed "Windows-only" USB device to a working native Linux stack,
November 13–14, 2026.

---

## 1. The problem

A TOP2013 universal IC programmer arrives — off-white box, ZIF socket, "TOP Programmer"
branding, connected over USB. It's a clone of the Toptronic TOP20xx family (Guangzhou
rebrand), sold with Windows-only software ("Topall"). The box identifies itself on the
USB bus as:

```
Bus 002 Device 020: ID 2472:0103
```

Goal: run the vendor software (which contains the proprietary chip algorithms — the
valuable part) on a Linux box, without a Windows machine.

The obvious first attempts fail in instructive ways, and the eventual solution is a
three-layer stack: a native libusb daemon, a recompiled 32-bit driver shim, and the
vendor GUI under Wine. This write-up follows the path that got there, including the
wrong turns.

---

## 2. Reconnaissance

### 2.1 What the kernel sees

The device enumerates as a CDC-ACM (serial) composite: interfaces bind to `cdc_acm`,
creating `/dev/ttyACM0`. Passive serial listening yields nothing — the protocol is not
line-oriented; it's raw bulk transfers. Descriptors (via `lsusb -v`) show bulk
endpoints `0x03` OUT and `0x81` IN on interface 1, with a CDC control interface 0.

### 2.2 What the vendor ships

The vendor package (seeit.fr mirror, "Setup_Topall_ver8") contains:

- `Topall.exe` — 32-bit Qt application, version 8.37 (2018-04-24)
- `device2013.lst` — chip definition lists
- a `Driver/` folder with a **libusb-win32** package (`libusb0.sys`, `libusb0_x86.dll`)
  and `Load_Usb.bat` which runs the installer on demand

So the app is not talking raw serial — it links against the ancient **libusb-0.1 API**
(via libusb-win32). That fact determines the whole strategy.

### 2.3 First strategy: run everything under Wine

`wine Topall.exe` gets surprisingly far: a window appears, then an error dialog —
*"We are now loading USB driver... Topwin will exit, You have to run Topall once
again"*. The vendor's `libusb0.sys` kernel driver obviously cannot exist on Linux, and
Wine's USB pass-through (`wineusb`) tries to emulate it. Under `WINEDEBUG=+wineusb`
the vendor DLL aborts inside Wine on an unimplemented call:

```
wine: Unimplemented function ntoskrnl.exe.IoOpenDeviceInterfaceRegistryKey, aborting
```

Dead end confirmed: the 2018 libusb-win32 build enumerates devices through the
Windows PnP/registry interface that Wine does not implement. No amount of udev
fiddling fixes a missing `ntoskrnl` export.

---

## 3. The pivot: a native daemon + a thin shim

Key insight: **we don't need to emulate Windows USB — we need to emulate libusb-0.1.**
The app resolves exactly ten functions by name from `libusb0_x86.dll`:

```
usb_init, usb_find_busses, usb_find_devices, usb_get_busses,
usb_open, usb_close, usb_claim_interface,
usb_bulk_write, usb_bulk_read, usb_strerror
```

That is a tiny, well-defined ABI. So the architecture becomes:

```
Topall.exe (Wine, 32-bit)
   │  loads "libusb0_x86.dll" — our recompiled shim (i686-w64-mingw32)
   ▼
shim.c: implements the 10 exports, serializes calls as text lines
   │  TCP 127.0.0.1:19103
   ▼
top2013d: native Linux daemon, libusb-1.0, real USB I/O
   ▼
TOP2013 (2472:0103), EP 0x03 OUT / 0x81 IN
```

The shim is compiled as a real PE32 DLL with a `.def` export list, so Wine loads it
like any other DLL. The daemon speaks a dead-simple line protocol:

```
OPEN 2472 0103   → OK
CLAIM 0          → OK
W 3 4 0e110000   → OK 4          (bulk write: ep, len, hex)
R 81 64          → OK 64 <hex>   (bulk read: ep, len)
CLOSE            → OK
```

Two subtleties found by reading the binary rather than guessing:

1. **Struct layouts.** libusb-0.1's `usb_bus`/`usb_device` are returned to the app,
   which dereferences hardcoded offsets. Ghidra showed Topall reading `bus.devices`
   at offset 520, `idVendor` at 532, `idProduct` at 534. The shim's structs pad to
   match exactly.
2. **Return-value semantics.** An early shim returned the transferred byte count
   from `usb_bulk_write`, like modern libusb-1.0. libusb-0.1 returns **0 on success**.
   Topall's handshake loop silently treated the count as an error and retried until
   it gave up. One-character fix, hours of confusion removed.

---

## 4. Talking to the hardware

With daemon + shim in place, the handshake works immediately from a shell:

```bash
exec 3<>/dev/tcp/127.0.0.1/19103
printf 'OPEN 2472 0103\nCLAIM 0\nW 3 4 0e110000\nW 3 1 07\nR 81 64\n' >&3
```

Response (64 bytes):

```
top2021 ver6.72
```

The device identifies itself as a **top2021** board running firmware 6.72 — a newer
model/firmware than the TOP2013 branding suggests, and newer than the 2018 software.

---

## 5. The second wall: the version whitelist

With USB working, Topall 8.37 *still* exits with the "loading USB driver" dialog.
So the failure isn't driver-level anymore. Time for structured reverse engineering
(REA/Ghidra MCP bridge, `search_strings` → `xrefs` → `procedure_pseudo_code`):

- The exit dialog string xrefs to `FUN_00423910`, which shows the message, runs a
  batch file via `WinExec`, then `exit(1)`.
- Its only caller is `FUN_0040aa20`, called from `main()` right after the window
  shows; it fires when a probe (`FUN_0041a120`) fails.
- `FUN_0041a120` is the startup probe: it sends `0x0e110000` + `0x07`, reads 0x40
  bytes, requires the reply to start with `'t'`, then **compares the reply prefix
  against a hardcoded whitelist**: `top853`, `top2004`…`top2009`, `top2011`,
  `top2013`, `top2015`, `top3000`, `top3100`, `top3200`, `top3300`, `top0081`,
  `top0082`, `top159`. `top2021` is **not** in 8.37's list. The device is fine; the
  2018 software just has never heard of it.

Searching strings in a newer release candidate: Topall **8.90** (2021-01-01) contains
`top2021 → 0x7e5` in the same comparison chain, plus "Update for Ver6.7x(2021.1.1)"
notes matching our firmware exactly.

Finding 8.90 in 2026: vendor site has it; the community mirror link from an
arcade-projects forum thread (`neohyphengeo.com/Topall8_new.rar`) is dead — but the
**Wayback Machine has the full 17.8 MB RAR archived** (2021 snapshot). One pitfall:
`7z` fails on this RAR5 file ("Unsupported Method"); `unrar` handles it. The
InstallShield `Setup.exe` payload was installed by running the installer itself under
Wine with GUI clicks (silent flags rejected by this packager).

---

## 6. Final failure, final fix: DLL search paths

Installing 8.90 puts the vendor's real libusb-win32 DLLs into the Wine prefix again —
and the app *still* shows the driver dialog, but the daemon log shows the handshake
succeeding twice. The error strings in the console (`libusb0-dll:err [os_init]`)
prove the app is loading the **vendor** DLL, not our shim.

Where from? Wine's DLL search for a 32-bit app in a 64-bit prefix prefers
`windows/syswow64`, not `system32`. We had replaced `system32/libusb0.dll` and the
app-dir copy — the decoys. The live copy was:

```
~/.wine/drive_c/windows/syswow64/libusb0.dll   ← what actually loads
```

Replace it with the shim. Relaunch. Result:

```
success: device 2472:0103 opened
success: claim_interface #0
```

…and a window titled **"Topall Ver8.90(2021-01-01)"** stays open. The log pane shows
`top2021 ve…` and `Connectting…`; the chip-selection dialog opens with the full
vendor/chip database. Done: ZIF socket → firmware → vendor algorithms, all the way
through, on Linux.

---

## 7. The finished stack

| Layer | Artifact | Notes |
|---|---|---|
| Kernel | udev rule `99-topall.rules` | world-rw device node; `cdc_acm` auto-detached by daemon |
| Native | `top2013d` (~120 lines C, libusb-1.0) | TCP 127.0.0.1:19103, line protocol, `TOPD_LOG=1` command log |
| Shim | `libusb0_x86.dll` (~150 lines C, mingw32) | 10 exports, offset-exact structs, TCP client |
| App | Topall 8.90 under Wine | vendor chip algorithms, unmodified binary |
| Entry | `~/bin/topall-run` | starts daemon if absent, launches Wine |

Everything is saved as a reusable skill (`top2013-linux-programmer`) and a hermem
milestone (`14cf35770821`) including the dead ends, so the next attempt starts here.

---

## 8. Lessons

1. **Identify the actual API boundary, not the platform boundary.** "Windows-only
   driver" collapsed into "ten C functions with a documented ABI." Once that was
   visible, the solution was ~270 lines of C total.
2. **Old API semantics are traps.** libusb-0.1's `bulk_write → 0` vs libusb-1.0's
   `bulk_transfer → byte count` was invisible in the decompiler (opaque pointer call)
   and only surfaced by reading libusb-0.1 docs and reasoning about why the app's
   retry loop behaved that way.
3. **A "device" error can be a software whitelist.** The handshake worked while the
   app still refused — decompiling the probe turned an unsolvable-sounding driver
   problem into a find-the-right-version problem. Check what the software *compares*
   before debugging what it *sends*.
4. **Wine DLL archaeology: know which copy loads.** 64-bit prefix + 32-bit app =
   `syswow64` wins. Replacing the wrong copy produced convincing near-misses.
5. **Archives save abandonware.** The only surviving mirror of the needed software
   version was a Wayback snapshot of a dead forum link. `unrar`, not `7z`, for RAR5.
6. **Instrument both ends.** The daemon's command log (`TOPD_LOG=1`) was the single
   most useful diagnostic: it separated "USB works" from "app is unhappy" in one
   glance, which is exactly the question the whole debugging session hinged on.

## 9. Status / next step

Verified: device enumeration, claim, handshake, firmware ID, chip database UI.
Not yet verified end-to-end: programming an actual chip. Planned first test:
AT28C256 EEPROM in the ZIF socket — write a pattern, read back, compare.
