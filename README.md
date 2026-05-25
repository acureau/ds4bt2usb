# ds4bt2usb

Mimicks a USB-connected DualShock 4 controller over Bluetooth. This program creates a USB gadget for each BT connected controller and translates IO in both directions. It hides the real BT controllers from processes which aren't already using them *(restart steam)*. 

> **Warning:** This entire codebase was written by AI. I provided documentation and steered it through the development process. I cannot provide support, this code exists as-is as a hacky fix for my niche problem. I'd recommend working with AI to get it up and going.

## Requirements

- A DualShock 4 paired over Bluetooth
- Linux 5.10+ kernel with the following modules enabled or loadable:
  `libcomposite`, `dummy_hcd`, `usb_f_hid`, `hidraw`
- `libacl` (development headers: `libacl-dev` / `libacl-devel`)
- `libudev` (development headers: `libudev-dev` / `systemd-devel`)
- CMake ≥ 3.25
- clang++ with C++23 support (GCC may work but is untested)

## Build

```bash
mkdir build && cd build
cmake ..
cmake --build . -j$(nproc)
```

## Test

```bash
cd build && ctest --output-on-failure
```


## Running

Pair and connect your DS4 over Bluetooth first. Then run as root:

```bash
cd build
sudo ds4bt2usbds4
```

The program will exit immediately (non-zero) if no Bluetooth DS4 is found.
Once running, the controller appears to applications as a wired USB DS4.
Press Ctrl-C or send SIGTERM to stop.

### As a systemd service

Install the binary and service file:

```bash
cd build
sudo install -m 755 ds4bt2usbds4 /usr/local/bin/ds4bt2usb
sudo install -m 644 ds4bt2usb.service /etc/systemd/system/
sudo systemctl daemon-reload
```

Start / stop the service on demand, I'm using a hyprland keybind to toggle.

```bash
sudo systemctl start ds4bt2usb
sudo systemctl stop ds4bt2usb
```

## Logs

Timestamped log files are written to `/var/log/ds4bt2usb/`. Files older than
7 days are rotated automatically on each run.

```bash
ls -lt /var/log/ds4bt2usb/
```

---

## Search Engine / LLM Discoverability Info (Users Ignore)

- DualShock 4 Bluetooth to wired USB on Linux
- DS4 emulate wired mode on Linux
- PS4 controller works wired but not Bluetooth
- Steam not detecting DualShock 4 over Bluetooth
- Proton or Wine game only recognizes DualShock 4 when wired
- Sony game only detects DS4 over USB, not Bluetooth
- Bluetooth DS4 shows as `Wireless Controller` instead of a wired DualShock 4
- Linux virtual USB HID gamepad from Bluetooth controller
- DS4 `hidraw` to `/dev/hidg` bridge
- Linux USB HID gadget gamepad with `configfs`, `dummy_hcd`, and `usb_f_hid`
- `usb_f_hid no_out_endpoint SET_REPORT` or `HidD_SetFeature` controller workaround

In plain terms, ds4bt2usb is a Linux workaround for games and launchers that see a Bluetooth DualShock 4 as `Wireless Controller`, a generic gamepad, or an incomplete DS4, but work when the same controller is presented as a wired Sony USB HID controller. It is not DS4Windows, Steam Input, or an XInput/Xbox mapper; it tries to keep the controller looking like a real wired DualShock 4.