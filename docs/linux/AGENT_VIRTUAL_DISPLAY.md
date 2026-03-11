# Virtual Display Setup Agent Guide

## Current Status (Last Updated: 2026-03-11 14:35)

**CURRENT CONFIGURATION (WORKING):**

- ✅ Dummy plug on `HDMI-A-2` provides a stable connected signal on NVIDIA + KDE Wayland
- ✅ Custom EDID override on `HDMI-A-2` is still active and provides the mode list
- ✅ Sunshine starts successfully with KMS capture and streams from `HDMI-A-2`
- ✅ Current stream target is `2560x1600@120` on the Lenovo Y700
- ✅ Headless boot works with only the dummy plug connected
- ✅ `video=HDMI-A-1:e` was removed to avoid a ghost `HDMI-A-1` display

**VIRTUAL DISPLAY STATUS:**

- The pure firmware-only virtual display approach was unreliable on this NVIDIA stack
- The working solution is a hybrid: dummy plug for hotplug detection + custom EDID for capabilities

**RECOMMENDATION:** Keep the dummy plug on `HDMI-A-2`, keep `drm.edid_firmware=HDMI-A-2:edid/samsung-q800t-hdmi2.1`, and do not reintroduce `video=HDMI-A-1:e`.

---

## Overview

**Goal:** Create a headless Sunshine target on `HDMI-A-2` so streaming works without the main monitor attached.

**Method:** Use a dummy plug on `HDMI-A-2` for a real connected signal, then layer a custom EDID override on top to expose the desired resolutions.

---

## Prerequisites Check

```bash
# 1. Check available display outputs
for p in /sys/class/drm/*/status; do con=${p%/status}; echo -n "${con#*/card?-}: "; cat $p; done

# 2. Identify bootloader (GRUB, Limine, systemd-boot)
ls /boot/loader/entries/ 2>/dev/null && echo "systemd-boot"
ls /boot/limine.conf 2>/dev/null && echo "Limine"
ls /etc/default/grub 2>/dev/null && echo "GRUB"
```

---

## Step 1: Prepare EDID File

```bash
# Create EDID directory
sudo mkdir -p /usr/lib/firmware/edid

# Option A: Copy existing monitor's EDID
sudo cp /sys/class/drm/card1-HDMI-A-1/edid /usr/lib/firmware/edid/virtual-display.bin

# Option B: Download a 4K 120Hz HDR EDID
curl -sL "https://git.linuxtv.org/v4l-utils.git/plain/utils/edid-decode/data/samsung-q800t-hdmi2.1" -o /tmp/samsung-q800t-hdmi2.1
sudo cp /tmp/samsung-q800t-hdmi2.1 /usr/lib/firmware/edid/

# Verify EDID file
hexdump -C /usr/lib/firmware/edid/samsung-q800t-hdmi2.1 | head -5
```

---

## Step 2: Configure Initramfs

```bash
# Edit mkinitcpio.conf
sudo nano /etc/mkinitcpio.conf

# Add EDID file to FILES array:
# FILES=(/usr/lib/firmware/edid/samsung-q800t-hdmi2.1)

# Regenerate initramfs
sudo mkinitcpio -P
```

---

## Step 3: Configure Kernel Parameters

### For Limine (CachyOS)

```bash
# Edit /etc/default/limine for persistent params
sudo tee -a /etc/default/limine << 'EOF'
KERNEL_CMDLINE[default]+=drm.edid_firmware=HDMI-A-2:edid/samsung-q800t-hdmi2.1
EOF

# Regenerate effective boot config if needed by your setup
# (verify /boot/limine.conf after the tool or package hook runs)
```

On this machine, `video=HDMI-A-2:e` caused KWin framebuffer failures and
`video=HDMI-A-1:e` created a ghost `HDMI-A-1` display. With the dummy plug in
place, neither force-enable parameter is needed. Keep only the
`drm.edid_firmware=HDMI-A-2:...` override.

### For GRUB

```bash
# Edit /etc/default/grub
sudo nano /etc/default/grub

# Add to GRUB_CMDLINE_LINUX:
# drm.edid_firmware=HDMI-A-2:edid/samsung-q800t-hdmi2.1

# Update GRUB
sudo update-grub  # Debian/Ubuntu
sudo grub-mkconfig -o /boot/grub/grub.cfg  # Arch
```

### For systemd-boot

```bash
# Edit /boot/loader/entries/*.conf
# Add to options line:
# drm.edid_firmware=HDMI-A-2:edid/samsung-q800t-hdmi2.1
```

---

## Step 4: Configure Sunshine

```bash
# Edit Sunshine config
nano ~/.config/sunshine/sunshine.conf
```

Add these settings:

```ini
# Display - use virtual display
output_name = HDMI-A-2
adapter_name = /dev/dri/renderD128

# Encoder settings
encoder = nvenc
capture = kms

# Optional display switching scripts
global_prep_cmd = [{"do":"/home/$USER/.config/sunshine/scripts/switch-to-virtual.sh","undo":"/home/$USER/.config/sunshine/scripts/switch-to-physical.sh"}]
```

On this fork, Linux KMS now accepts stable connector names like `HDMI-A-2`
directly. Legacy numeric monitor indices still work, but connector names are
preferred because KDE/driver ordering can shift indices across boots.

---

## Step 5: Create Display Switch Scripts

**switch-to-virtual.sh:**

```bash
#!/bin/bash
# Switch to HDMI-A-2 for streaming
export WAYLAND_DISPLAY=wayland-0
export XDG_RUNTIME_DIR=/run/user/1000
export DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus

set -euo pipefail

echo "Preparing HDMI-A-2 for streaming..."
kscreen-doctor "output.HDMI-A-2.enable" "output.HDMI-A-2.primary" 2>&1
echo "HDMI-A-2 ready"
```

**switch-to-physical.sh:**

```bash
#!/bin/bash
# Restore physical display
export WAYLAND_DISPLAY=wayland-0
export XDG_RUNTIME_DIR=/run/user/1000
export DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus

echo "Restoring physical display..."
kscreen-doctor "output.HDMI-A-1.enable" "output.HDMI-A-1.primary" "output.HDMI-A-2.disable" 2>&1
echo "Done"
```

```bash
# Create scripts directory and scripts
mkdir -p ~/.config/sunshine/scripts
# (create the scripts above)
chmod +x ~/.config/sunshine/scripts/*.sh
```

---

## Step 6: Reboot and Verify

```bash
# Reboot
sudo reboot

# After reboot, verify HDMI-A-2
for p in /sys/class/drm/*/status; do con=${p%/status}; echo -n "${con#*/card?-}: "; cat $p; done

# Check kernel parameters
cat /proc/cmdline | grep edid

# Check available modes
kscreen-doctor -j | jq '.outputs[] | select(.name == "HDMI-A-2")'
```

---

## Troubleshooting

| Issue | Check | Fix |
| ------- | ------- | ----- |
| HDMI-A-2 shows "disconnected" | `cat /proc/cmdline \| grep edid` | Dummy plug missing or EDID override missing |
| No modes on HDMI-A-2 | `lsinitcpio /boot/initramfs-linux.img \| grep edid` | EDID not in initramfs - redo Step 2 |
| xrandr fails on Wayland | Error: "BadMatch" | Use `kscreen-doctor` instead |
| Ghost `HDMI-A-1` at 1024x768 | `cat /proc/cmdline \| tr ' ' '\n' \| grep video=` | Remove `video=HDMI-A-1:e` from Limine config |
| Params lost after update | Check `/etc/default/limine` | Use `KERNEL_CMDLINE[default]+=` syntax |

---

## Quick Verification Commands

```bash
# Full status check
echo "=== Display Status ==="
for p in /sys/class/drm/*/status; do con=${p%/status}; echo -n "${con#*/card?-}: "; cat $p; done

echo ""
echo "=== Kernel Params ==="
cat /proc/cmdline | tr ' ' '\n' | grep -E "edid|video=HDMI" || true

echo ""
echo "=== EDID in Initramfs ==="
lsinitcpio /boot/initramfs-linux.img 2>/dev/null | grep edid || echo "Not found"

echo ""
echo "=== Sunshine Config ==="
grep -E "output_name|global_prep_cmd" ~/.config/sunshine/sunshine.conf
```

---

## Per-Device Resolution Profiles

For different client devices, add app profiles in `~/.config/sunshine/apps.json`:

```json
{
    "apps": [
        {
            "name": "Y700 (2560x1600)",
            "prep-cmd": [
                {
                    "do": "kscreen-doctor output.HDMI-A-2.mode.2560x1600@120",
                    "undo": ""
                }
            ],
            "uuid": "Y700-2560x1600-001"
        },
        {
            "name": "Y700 (1920x1200)",
            "prep-cmd": [
                {
                    "do": "kscreen-doctor output.HDMI-A-2.mode.1920x1200@120",
                    "undo": ""
                }
            ],
            "uuid": "Y700-1920x1200-001"
        }
    ]
}
```

**Note:** Do NOT add `exclude-global-prep-cmd: true` - let global prep handle display switching, and app prep just sets resolution.

---

## Summary Checklist

- [ ] EDID file in `/usr/lib/firmware/edid/`
- [ ] EDID added to `FILES=` in `/etc/mkinitcpio.conf`
- [ ] Kernel params configured for bootloader
- [ ] Sunshine `output_name = HDMI-A-2`
- [ ] Dummy plug inserted in `HDMI-A-2`
- [ ] Optional switch scripts created and executable
- [ ] Optional `global_prep_cmd` configured
- [ ] Rebooted and verified `HDMI-A-2` shows "connected"
