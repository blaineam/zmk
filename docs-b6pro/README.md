# Keychron B6 Pro (US, PID 0x076B) – KVM-friendly USB HID

Built from Keychron/zmk branch `keychron_bpro` @ c284513 + `b6pro-kvm-hid-split.patch`
(shield keychron_b6_usn, board keychron / nRF52840). Build workspace: ~/Worktrees/b6pro (Docker zmk-build-arm:3.2).

Fix: USB keyboard moved to its own plain boot-keyboard interface (no report IDs, 8-byte reports);
NKRO overflow / media keys / mouse moved to a separate interface. BLE is unchanged.

Flash: cable mode, toggle on Win, hold fn + NUMPAD minus (top-right of numpad) for 3 s (blue flashing LED) -> NRF52BOOT drive appears ->
first copy CURRENT.UF2 off the drive if present (backup), then drag b6pro_us_v1.0.1-kvm.uf2 onto it.
Restore stock: launcher.keychron.com firmware update.
Verified working on L1T KVM 2026-12-13. Stock backup: b6pro_stock_CURRENT_backup.uf2

## Build

```
git clone -b b6pro-kvm-hid-split https://github.com/blaineam/zmk.git && cd zmk
west init -l app && west update && west zephyr-export
cd zephyr && git am ../0001-esb-nrf-fix.patch && cd ../app
west build -b keychron -p -- -DSHIELD=keychron_b6_usn   # run in docker zmkfirmware/zmk-build-arm:3.2
# output: app/build/zephyr/zmk.uf2
```
