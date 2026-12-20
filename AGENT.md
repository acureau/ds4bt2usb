# Agent instructions for ds4bt2usbds4

## What this is

`ds4bt2usbds4` is a root Linux daemon. It takes a DualShock 4 connected over
Bluetooth, hides it from the OS, and re-exposes it as a wired USB DS4 through a
configfs/dummy\_hcd USB HID gadget. Wine games that reject BT controllers work
with the wired emulation.

No CLI. No config file. It finds the controller, runs the bridge, and exits cleanly on signal.

## File map

```
src/main.cpp                    Entry point — 10-step auto flow
src/app/logging.{hpp,cpp}       File logger (/var/log/ds4bt2usb/), log_rotate
src/app/run_state.{hpp,cpp}     /run/ds4bt2usbds4/ PID + stale-state RAII
src/app/shutdown.{hpp,cpp}      signalfd (SIGINT/SIGTERM/SIGHUP) + SIGPIPE block
src/linux/acl.{hpp,cpp}         libacl HiddenDeviceNode RAII (deny_user)
src/linux/configfs.{hpp,cpp}    configfs path helpers
src/linux/epoll.{hpp,cpp}       linux::Epoll RAII wrapper
src/linux/evdev_grab.{hpp,cpp}  EVIOCGRAB RAII
src/linux/fd.hpp                linux::UniqueFd (owning file descriptor)
src/linux/modules.{hpp,cpp}     modprobe: libcomposite, dummy_hcd, usb_f_hid
src/linux/file.{hpp,cpp}        checked file/configfs I/O helpers
src/linux/sysfs.{hpp,cpp}       sysfs reads
src/linux/udev.{hpp,cpp}        libudev enumeration + hotplug
src/ds4/crc32.{hpp,cpp}         CRC32 table — seed 0xa1 prepended before BT report
src/ds4/ds4_reports.{hpp,cpp}   parse_bt_input_report / encode_bt_output_report
src/ds4/ds4_state.hpp           Ds4State, Ds4Output, Ds4Touchpad structs
src/ds4/ds4_bt.{hpp,cpp}        BT HID raw I/O
src/ds4/ds4_usb.{hpp,cpp}       USB gadget HID raw I/O
src/ds4/ds4_output.{hpp,cpp}    Output report forwarding BT ↔ USB
src/gadget/configfs_cleanup.{hpp,cpp}  Remove stale configfs entries on start
src/gadget/ds4_descriptor.{hpp,cpp}    HID report descriptor bytes
src/gadget/usb_hid_gadget.{hpp,cpp}    UsbHidGadget RAII — configfs + dummy_hcd
src/bridge/bridge.{hpp,cpp}     BridgeConfig, run_bridge() — delegates to ControllerManager
src/bridge/bridge_thread.{hpp,cpp}  Per-controller epoll hot-loop
src/bridge/controller_manager.{hpp,cpp}  udev enum + hotplug → BridgeThread pool
```

## Key implementation facts

| Fact | Value |
|------|-------|
| BT input report ID | 0x11, 78 bytes |
| BT CRC32 seed | 0xa1 (prepended before the 74-byte payload) |
| USB input report ID | 0x01, 64 bytes |
| USB output report ID | 0x05, 32 bytes |
| BT output report ID | 0x11, CRC appended |
| Profile | hardcoded `ds4-v2` |
| Wine compat | `no_out_endpoint=true` in GadgetConfig |
| Resend timer | timerfd, 62.5 Hz |
| Run state dir | `/run/ds4bt2usbds4/` |
| Log dir | `/var/log/ds4bt2usb/` |
| UDC | `/sys/class/udc/<first-found>` |
| DS4 BT VIDs/PIDs | VID 054c, PID 05c4 or 09cc, bus bluetooth |

## Build + test

```bash
cmake -B build
cmake --build build -j$(nproc)
cd build && ctest --output-on-failure
```

Format sources before committing:

```bash
find src tests -name '*.cpp' -o -name '*.hpp' | xargs clang-format -i
```

CMakeLists uses `file(GLOB_RECURSE)` — no manual edits needed when adding/removing `.cpp` files.

## Architecture

```
main.cpp
  → linux::load_required_modules()        # modprobe
  → udev: find DS4 over BT               # exit if none
  → app::log_init(debug, log_file)
  → app::log_rotate(log_dir, 7)
  → atexit: UsbHidGadget::cleanup_owned()
  → app::install_shutdown_handler()       # signalfd
  → app::read_stale_run_state()           # run gadget cleanup if stale
  → bridge::run_bridge(cfg, signal_fd)
      └─ ControllerManager
            ├─ udev enum: add BridgeThread per DS4
            ├─ udev hotplug: add/remove threads
            └─ BridgeThread (per controller)
                  ├─ UsbHidGadget (configfs/dummy_hcd)
                  ├─ HiddenDeviceNode (libacl deny_user)
                  ├─ evdev EVIOCGRAB
                  └─ Epoll hot-loop
                        ├─ hidraw read → parse_bt → encode_usb → write gadget
                        ├─ gadget read (output) → parse_usb_out → encode_bt → write hidraw
                        ├─ timerfd: resend at 62.5 Hz (Wine compat)
                        └─ GET_REPORT ioctl (EPOLLPRI on gadget fd)
```

## Implementation

### BridgeThread startup (per controller)

1. `pthread_setschedparam(SCHED_FIFO, priority=1)` — preempts normal scheduler for latency.
2. `RealDs4Bt::open(hidraw_path)` — opens `/dev/hidrawN`, validates VID/PID/bus-type, reads firmware and calibration reports.
3. udev sibling lookup → `EvdevGrab` on each `eventN` node (EVIOCGRAB keeps the OS from handling the real controller).
4. ACL deny: `HiddenDeviceNode::deny_user(node, SUDO_USER)` on hidraw + all event nodes — desktop user loses read access while the daemon runs.
5. `VirtualDs4Usb::create(index, profile, udc)` — builds configfs tree for `ds4bt2usbds4-{index}`, binds to `dummy_udc.{index}`, opens `/dev/hidg{index}` R/W. Profile is auto-selected from the real DS4's PID (v1→`05c4`, v2→`09cc`).
6. `Epoll` set up with four event sources (below), then blocking `epoll_wait` loop.

### Epoll hot-loop event sources

| Source | Event | Action |
|--------|-------|--------|
| `hidrawN` fd | `EPOLLIN` | `read()` 78-byte BT report → `parse_bt_input_report()` → `Ds4State` → `encode_usb_input_report()` → `write()` to `hidgN` |
| `hidgN` fd | `EPOLLIN` | `read()` 32-byte USB output report → `parse_usb_out_report()` → accumulate `Ds4Output` (valid-bit merge) → `encode_bt_output_report()` → `write()` to `hidrawN` |
| `hidgN` fd | `EPOLLPRI` | `GADGET_HID_READ_GET_REPORT_ID` ioctl → fetch pending GET_REPORT ID → preload response via `GADGET_HID_WRITE_GET_REPORT` |
| timerfd (62.5 Hz) | `EPOLLIN` | Re-send `latest_state` to `hidgN` — keeps the host seeing fresh reports even when the controller is idle (Wine compat) |
| stop eventfd | `EPOLLIN` | Set `done = true` → fall out of loop |

### Output accumulation

Each USB output report carries a `valid_flag0` byte (byte[1]) whose bits select which fields are present:
- Bit 0: rumble (small_motor, big_motor)
- Bit 1: lightbar color (r, g, b)
- Bit 2: lightbar flash (on_time, off_time)

The bridge maintains an `accumulated_output` (`Ds4Output`) and applies only the fields whose valid bits are set in each incoming report. This prevents a rumble-only update (which carries lightbar bytes = 0) from turning off the LED. The accumulated value is only forwarded to BT when it differs from the last-sent value (`Ds4Output::operator==` compares actual output state, ignoring valid_flags).

### Cleanup chain (reverse RAII)

On stop: Epoll loop exits → `VirtualDs4Usb` destructor unbinds and removes configfs tree → `EvdevGrab` destructors release EVIOCGRAB → `HiddenDeviceNode` destructors restore ACLs. `UsbHidGadget::cleanup_owned()` (atexit) is a belt-and-suspenders sweep for SIGKILL survivors.

## Common pitfalls

- `O_RDWR` / `::open` require `<fcntl.h>` — it is not pulled in by `<unistd.h>` in GCC.
- BT parse: bytes[3..] map to USB bytes[1..] — BT offset = USB offset + 2.
- `Ds4Touchpad` has `finger[2]` (array), not `fingers`.
- Tests that call `app::log_init` must use the two-argument form: `log_init(level, path)`.
- The `StaleRunState::pid` field is `std::string`, checked with `!stale.pid.empty()`.
- `bridge::BridgeConfig` has exactly 2 fields: `udc`, `on_ready`.
- `Ds4Output::valid_flags` mirrors `valid_flag0` from USB byte[1]: BIT(0)=rumble, BIT(1)=lightbar color, BIT(2)=lightbar blink. **Always parse it** from the USB output report. In the bridge thread, maintain an `accumulated_output` and only update fields whose valid bit is set. Never forward a raw report directly — rumble-only updates have lightbar bytes = 0 which would turn off the LED.
- `Ds4Output::operator==` ignores `valid_flags` by design — it compares the actual output state only. This makes deduplication in the bridge thread correct.

## References

### Linux kernel — DualShock 4 driver
- **hid-playstation.c** (primary): <https://github.com/torvalds/linux/blob/master/drivers/hid/hid-playstation.c>
- **hid-sony.c** (legacy): <https://github.com/torvalds/linux/blob/master/drivers/hid/hid-sony.c>
- HID subsystem entry point: <https://github.com/torvalds/linux/blob/master/drivers/hid/hid-core.c>

### USB gadget / configfs / dummy_hcd
- USB gadget configfs documentation: <https://www.kernel.org/doc/html/latest/usb/gadget_configfs.html>
- USB HID gadget driver: <https://github.com/torvalds/linux/blob/master/drivers/usb/gadget/function/f_hid.c>
- dummy\_hcd (software UDC): <https://github.com/torvalds/linux/blob/master/drivers/usb/gadget/udc/dummy_hcd.c>
- USB gadget API for Linux: <https://www.kernel.org/doc/html/latest/driver-api/usb/gadget.html>

### USB HID specification
- HID Usage Tables 1.5: <https://usb.org/sites/default/files/hut1_5.pdf>
- Device Class Definition for HID 1.11: <https://www.usb.org/sites/default/files/hid1_11.pdf>
- USB 2.0 specification: <https://www.usb.org/sites/default/files/usb_20_20231018.zip>

### Linux input subsystem
- Input event codes (`linux/input-event-codes.h`): <https://github.com/torvalds/linux/blob/master/include/uapi/linux/input-event-codes.h>
- hidraw interface: <https://www.kernel.org/doc/html/latest/hid/hidraw.html>
- evdev EVIOCGRAB ioctl: <https://github.com/torvalds/linux/blob/master/include/uapi/linux/input.h>
- HID UHID interface: <https://www.kernel.org/doc/html/latest/hid/uhid.html>

### libudev
- libudev reference manual: <https://www.freedesktop.org/software/systemd/man/latest/libudev.html>
- udev rules documentation: <https://www.freedesktop.org/software/systemd/man/latest/udev_rules.html>

### libacl / POSIX ACL
- libacl API: <https://man7.org/linux/man-pages/man3/acl.3.html>
- `acl_set_file(3)`: <https://man7.org/linux/man-pages/man3/acl_set_file.3.html>

### Linux system calls used
- `timerfd_create(2)`: <https://man7.org/linux/man-pages/man2/timerfd_create.2.html>
- `epoll_create(2)`: <https://man7.org/linux/man-pages/man2/epoll_create.2.html>
- `eventfd(2)`: <https://man7.org/linux/man-pages/man2/eventfd.2.html>
- `signalfd(2)`: <https://man7.org/linux/man-pages/man2/signalfd.2.html>

### DS4 protocol reverse engineering
- DS4 USB/BT report layout (psdevwiki): <https://www.psdevwiki.com/ps4/DS4-BT>
- DS4 USB wired report (psdevwiki): <https://www.psdevwiki.com/ps4/DS4-USB>
- DS4Windows protocol notes: <https://github.com/Ryochan7/DS4Windows/wiki>
- CRC32 seed 0xa1 usage: documented in hid-playstation.c `dualshock4_checksum` comment

### Bluetooth HID
- Bluetooth HID Profile 1.1: <https://www.bluetooth.com/specifications/specs/human-interface-device-profile-1-1/>
- hidraw over Bluetooth: kernel handles this transparently; BT HID descriptor negotiation is in `net/bluetooth/hidp/`

## Coding style

**Language**: C++23, `-Wall -Wextra`, no exceptions outside of setup paths.

**Formatting**: `clang-format` — run `find src tests -name '*.cpp' -o -name '*.hpp' | xargs clang-format -i` after editing.

**Comments**:

- Every header and source file opens with a one- or two-line `// ...` comment
  describing its purpose and any non-obvious design rationale. Keep it concise.
  Place it immediately after `#pragma once` for headers, or before the first
  `#include` for `.cpp` files.
- Inline comments explain *what* the code is doing when the code alone is not
  clear. They do not explain *why* at length — that belongs in the file header.
- Do not add step numbers (`// 1.`, `// 2.`) to sequential code.
- Do not add section-divider lines (`// -------`, `// =======`).
- Do not add multi-line reasoning blocks inside function bodies; move the
  rationale to the file header instead.

