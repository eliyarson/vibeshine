# Linux Machine-Service Architecture: Lessons Learned

This file records the design constraints behind Vibeshine's supported Linux
pre-login implementation. It intentionally replaces the old per-user setup
notes; use the repository `AGENTS.md` for current commands.

## Why the old model failed

A user service cannot be the machine's pre-login authority. Its home-scoped
state disappears from the greeter's view, its display and audio credentials
belong to one login session, and carrying those credentials through PAM or a
handoff races the compositor. Restarting that service during login also caused
long stalls and X connection errors. File capabilities on a user-writable or
public executable made the trust boundary worse without solving session
ownership.

The supported model therefore has one persistent machine identity and treats
each greeter or desktop as a temporary execution context. Login intentionally
ends the greeter stream. The controller waits for the new compositor to become
authoritative, writes a new generation record, and starts a fresh host. No
stream or session credential is passed across the transition.

### Display power after suspend

An enabled KScreen output is not proof of active scanout. On 2026-09-06,
Virtual-1 remained connected/enabled in KScreen while the kernel connector was
disabled by DPMS. Waking it without holding a PowerDevil inhibitor allowed KDE
to turn it off again before streaming. A successful fix must acquire inhibition
before the Wayland DPMS wake, before topology preparation and encoder probing.

Native pending launches and active RTSP/WebRTC capture share a generation-bound
display-power lease. The capability-free `vibeshine-display-power` helper is
exec'd by the session broker only after permanently dropping UID/capabilities;
GIO is not linked into the privileged broker. It retries initial readiness
within a hard deadline, reacquires inhibition after PowerDevil replacement,
and wakes again after logind's resume notification. Subsequent launches issue
a bounded wake against the existing lease. Retained virtual outputs, paused
applications and input-only clients do not own the lease; teardown releases it
after capture/display cleanup. Greeters can wake without a PowerDevil service.
If the session/system bus itself disconnects, the next acquisition replaces
the dead worker without dropping existing owners. An unreapable DPMS child
terminates the lease instead of spawning repeated stuck children.

Capture also drops accidental DRM master ownership on every primary node,
including physical NVIDIA/i915 cards opened only for enumeration. Retaining
master can interfere with logind/KWin reclaiming a GPU after suspend or VT
changes. This prevents capture from causing that ownership conflict; it does
not authorize VT switching, session activation or restarting an already-wedged
compositor. A persistent KWin `The session is not active` error is distinct
from DPMS-off and must not be disguised as successful recovery.

On 2026-09-07, another display-wake 503 followed NVIDIA Xid 109 in a game's
`GameThread`, then Xid 119 and a GSP heartbeat timeout. Both KWin and a host
thread were blocked in the NVIDIA kernel driver's `os_acquire_rwlock_read`.
This failure needs GPU reset/reboot recovery; display wake retries cannot
repair that kernel state. Preserve the first GPU fault and blocked stacks
before recovery rather than treating the later 503 as the original fault.

The same incident exposed orphaned controller probes. The controller has
`CAP_SETUID`/`CAP_SETGID`, but no `CAP_KILL`: a root `timeout` cannot signal a
Wayland/X11/systemctl client after `setpriv` drops its UID. Run the cancellation
monitor under the target UID as well. A later outer watchdog bounds the caller
if identity setup stalls. The final session command can use up to two seconds
of cancellation grace after its operation deadline; the 30-second quiesce
budget plus this grace fits the unit's 35-second stop timeout. Tests must cover
the restricted root capability set, not only an unrestricted root shell.

The user manager's inherited environment is not proof that graphical clients
can connect. KWin may generate a new Xwayland display and Xauthority file only
after its service begins, leaving later D-Bus- or systemd-activated programs
with missing or stale values even while the desktop itself appears healthy.
Publish the compositor-generated `WAYLAND_DISPLAY`, `DISPLAY`, and `XAUTHORITY`
as part of KWin's own start transaction, after validating the exact session
KWin process and runtime objects. A bounded native `ExecStartPost` helper keeps
that repair on the desktop compositor lifecycle boundary. It is deliberately
nonfatal so a publication error cannot terminate KWin; the error remains in the
unit journal and missing credentials remain a readiness failure. The greeter
does not start Xwayland and must not receive this hook. Polling daemons,
application wrappers, PAM handoffs, and controller-side environment mutation
do not belong on this path.

## Files, state, and policy have different owners

Linux's equivalent of the relevant Windows split is:

- program code and immutable assets: root-owned `/usr`;
- administrator policy: root-owned `/etc/vibeshine`;
- service data shared across logins: `/var/lib/vibeshine`, accessible only to
  the dedicated service account;
- transient orchestration: root-created `/run/vibeshine`.

Making `/usr/share/vibeshine` writable is not necessary for shared settings and
would allow code/data replacement. Shared state belongs in `/var/lib`; only an
administrator may change machine policy. Ordinary users are not members of a
privileged Vibeshine group.

## Privilege belongs at narrow boundaries

The public host binary and broker client have no file capabilities. A separate
private host inode has only the two permitted file capabilities KMS capture
and scheduling require. Its loader enters with no effective, inheritable, or
ambient capabilities; startup verifies that exact set and locks in
`no_new_privs` before parsing configuration.

A root-only broker similarly enters with permitted-only identity/kill
capabilities and raises an effective capability only around the exact syscall
that needs it. It performs only enumerated display, audio, provider, and
application operations. It authenticates the service peer,
validates the root session record and generation, then permanently drops to
the selected login identity before touching that session's runtime. Paths are
not authority: operations are semantic and inputs are bounded. Worker cgroups
must be killed and proven gone whenever the bound session changes.

Application cancellation cannot depend only on a successful systemd control
request. A capability-free supervisor in the user service also watches a pipe
whose sole writer belongs to the generation-bound broker worker. Worker or
broker death closes that pipe and triggers bounded TERM/KILL cleanup of the
controlled application descendants.

## Never have root traverse a live user tree

Checking a path and then recursively copying it as root is unsafe because a
user can replace entries between validation and use. Legacy migration instead
creates a root-controlled staging area and runs a tiny importer that drops to
the source user before opening the profile. Confined `openat2` traversal,
regular-file-only policy, snapshot checks, and strict resource limits reduce
both path races and denial-of-service risk. Root only validates and publishes
the resulting isolated copy.

Migration is not reset. Valid identity, certificates, pairing state, settings,
applications, and covers must survive an upgrade. State deletion requires an
explicit administrator reset or package purge and must refuse unexpected
mounts.

## Package lifecycle is part of the security model

DEB, Arch, and RPM hooks must close the broker socket first, stop every broker
worker, stop the controller and host, run cleanup, and verify the cgroups and
trusted session record are gone before replacing binaries. The same procedure
must converge on first install, partial previous installs, upgrade, removal,
and retry. Every package format must ship the same broker, application
supervisor, importer, provider scanner, units, and capability policy.

An explicit `BUILD_VERSION` must win over an old cache or missing environment
variable. Before release, inspect the locally staged package for the intended
version and complete manifest; never use remote CI as the first validation of
a packaging change.

## Pre-login has a deliberately smaller feature surface

The greeter may expose only the passive Desktop stream. Arbitrary application
launch, Steam/Lutris synchronization, and policy changes belong to an
authenticated desktop/admin context. New pairing requests are accepted at the
greeter: completing one still requires the Web UI login to submit the PIN, so
refusing them was a GameStream habit rather than a Vibeshine requirement.
Pairing requests and HTTP bodies need hard size/count limits and timer-driven
expiry rather than cleanup only when another request arrives.

Every enabled client in the service-owned pairing database is authorized
before login; there is deliberately no second machine allowlist. Disabled,
unknown, malformed, or ambiguous pairing state fails closed.

Provider scanning runs as the selected session user. Its response is bounded
and path-free so the machine host never consumes user-controlled executable or
filesystem authority. Linux enables Steam; Playnite remains Windows-only.

## Readiness is end-to-end

`active (running)`, a reachable Web UI, and open TCP ports do not prove a
working stream. On this host, readiness requires:

- the controller bound the exact active local seat0 KDE Wayland session;
- the managed virtual output exists and KMS uses event-driven Vibeshine DRM
  capture;
- the H.264 encoder probe succeeds (HEVC and AV1 are optional and depend on
  the GPU generation; requiring them would lock out every pre-AV1 GPU);
- required UDP ports are listening/reachable;
- a real client can connect at the greeter, disconnect at login, and reconnect
  to the desktop.

The controller bounds its compositor probes and treats an unhealthy KWin as a
session-readiness failure. It closes broker admission before cleanup and will
not republish a binding until host, broker, and application cgroups are proven
empty. A GPU process stuck in uninterruptible kernel sleep can still require a
reboot, but it cannot leave a trusted half-running host advertised by the new
architecture.

The Web restart action must also return to that controller boundary. A machine
host exits instead of re-executing itself in place, because an in-place exec
would bypass the wrapper's one-time KMS and encoder readiness gate. The
controller then starts a fresh wrapper and repeats the complete proof.

The installed and loaded `vibeshine_drm` versions may differ after a package
update because the compositor holds the old module. A reboot, not merely a
Vibeshine restart, is required in that case.

## The KWin GPU bridge must not modify KWin

The virtual display lives on a faux bus and has no render node. The bridge
opens a real NVIDIA render node for only that virtual device's GBM allocator,
while KWin keeps the original KMS fd and applies its own primary-selection policy.
GBM/EGL can identify the actual renderer and KWin uses its normal per-output
import path. Do not spoof the virtual device's PCI identity in libdrm: that
gives every in-process graphics consumer an inconsistent duplicate NVIDIA
device and can break an unrelated Virtio console on multi-GPU hosts.

NVIDIA virtual-output allocation is automatic, using the lowest stable PCI
address when multiple NVIDIA renderers exist. `VIBESHINE_KWIN_RENDER_PCI`
overrides that default; an invalid or unmatched explicit choice fails closed.
The encoder's `adapter_name` is independent and must not be used to override
the seat primary. See the dependency's `linux/kwin-gpu-bridge.md` for the
desktop/login configuration and runtime verification boundaries. Accelerating
the faux renderer can affect KWin's own GPU ordering; the bridge does not promise
an unchanged primary GPU.

Both bridge-specific KWin drop-ins disable SHM udmabuf import before process
initialization, so KWin does not mistake NVIDIA EGL behind faux KMS for a
renderer that can sample udmabuf. SHM retains CPU upload; normal DMA-BUF import
remains enabled. Imported PRIME frames created without explicit modifiers must
be exported as unknown layout and never CPU-mapped as linear merely because
plain AddFB2 supplied a zero modifier. Native dumb linear buffers stay linear.

The distro `kwin_wayland` carries `cap_sys_nice` so it can take realtime
scheduling. That puts the dynamic loader into secure-execution mode, which
ignores `LD_PRELOAD` paths. An earlier build stripped the capability from the
vendor binary, re-stripped it after every KWin update, and cost every KDE user
KWin's realtime priority. Do not do that again. glibc's documented rule for
privileged programs is used instead: the bridge is installed in the trusted
system library directory with the set-user-ID bit and preloaded by bare name.
The bit is only a trust marker; the loader also removes `LD_PRELOAD` from the
process environment, so compositor children never inherit the bridge. Because
any set-user-ID program could be started with the library preloaded, every hook
in it stays a pass-through unless the process is `/usr/bin/kwin_wayland`.

A capability-bearing KWin is also non-dumpable, so `/proc/PID/exe`,
`/proc/PID/environ`, and the ownership of `/proc/PID` itself are root-only
even for the session user. The session-environment helper therefore identifies
the compositor through the world-readable `cgroup`, `status`, and `comm` files
and only uses the `exe` link when it is readable. Any future helper that
inspects KWin must assume the same.

The cleaner long-term options are a KWin feature that maps a display device to
a render node through udev, or registering the virtual DRM device under the
NVIDIA PCI device in the kernel. The kernel route changes what every libdrm
consumer sees and was judged too wide for the first release.

## Review discipline

Architecture and privilege changes receive a defensive Daybreak review before
installation. Build, full tests, package generation, manifest inspection, and
static lifecycle tests run locally. After the user confirms an actual
pre-login connection on the installed system, a final Daybreak audit covers
the live units, ownership, capabilities, logs, and runtime behavior before the
release is committed and pushed.

---

# Appendix: Fork-local build and setup learnings (Arch/CachyOS)

These are this fork's original build and setup notes, preserved verbatim. The
architecture lessons above supersede them as the description of the service
model; this appendix remains the record of how the fork's Linux build was
brought up and debugged.

## Overview

This document captures all learnings from building and configuring Vibeshine (a Sunshine fork) on Arch Linux with Boost 1.89+, NVIDIA GPU, and Wayland.

---

## 1. Build Fixes for Linux (Boost 1.89+)

### Problem

Vibeshine/Sunshine fails to build on Linux with Boost 1.89+ due to API changes and Windows-only code not properly guarded.

### Files Modified

| File | Issue | Fix |
| ------ | ------- | ----- |
| `src/boost_process_shim.h` | Missing Boost.Process v2 headers | Added `#include <boost/process/v2/stdio.hpp>` and `<boost/process/v2/start_dir.hpp>` |
| `src/platform/linux/misc.cpp` | API rename in Boost 1.89 | Changed `v2::start_dir` → `v2::process_start_dir` |
| `src/process.cpp` | Windows-only code | Wrapped `display_helper_integration` in `#ifdef _WIN32` |
| `src/nvhttp.cpp` | Windows-only VDISPLAY code | Wrapped `VirtualDisplayDriverReady` in `#ifdef _WIN32` |
| `src/config.cpp` | Windows-only Playnite | Wrapped `apply_playnite()` in `#ifdef _WIN32` |
| `src/webrtc_stream.cpp` | WebRTC-only code | Wrapped in `#ifdef SUNSHINE_ENABLE_WEBRTC` |
| `third-party/Simple-Web-Server/CMakeLists.txt` | `boost_system` link error | Removed `boost_system` (header-only in Boost 1.89+) |

### Build Commands

```bash
# Install dependencies (Arch Linux)
sudo pacman -S cmake ninja gcc cuda nvidia-utils libva libvdpau \
    avahi miniupnpc openssl opus libpulse libpipewire libdrm \
    libevdev libcap libnotify libayatana-appindicator

# Clone and build
git clone https://github.com/Nonary/vibeshine.git
cd vibeshine
git checkout vibe
git checkout -b fix/linux-build-boost-1.89
# Apply patches...
mkdir build && cd build
cmake .. -DCMAKE_INSTALL_PREFIX=~/.local -DSUNSHINE_ENABLE_CUDA=ON
cmake --build . --parallel
cmake --install .
```

---

## 2. Network Configuration

### Problem

Vibeshine not discoverable on other devices - no video streaming working.

### Root Causes

1. **UFW Firewall** was blocking required ports
2. **mDNS** blocked between wired/wireless clients on some routers
3. **UDP ports** not open for video streaming

### Required Ports

| Port | Protocol | Purpose |
| ------ | ---------- | --------- |
| 47989 | TCP | GameStream pairing |
| 47990 | TCP | Web UI (HTTPS) |
| 47984 | TCP | RTSP |
| 48010 | TCP | Video/control |
| **47998** | **UDP** | **Video streaming (CRITICAL)** |
| **47999** | **UDP** | **Control channel (CRITICAL)** |
| **48000** | **UDP** | **Video streaming (CRITICAL)** |
| 5353 | UDP | mDNS/Bonjour discovery |

### UFW Firewall Rules

```bash
# TCP ports
sudo ufw allow 47989/tcp comment 'Sunshine GameStream'
sudo ufw allow 47990/tcp comment 'Sunshine Web UI'
sudo ufw allow 47984/tcp comment 'Sunshine RTSP'
sudo ufw allow 48010/tcp comment 'Sunshine Video'

# UDP ports (CRITICAL for video)
sudo ufw allow 47998/udp comment 'Sunshine Video 1'
sudo ufw allow 47999/udp comment 'Sunshine Control'
sudo ufw allow 48000/udp comment 'Sunshine Video 2'
sudo ufw allow 48002/udp comment 'Sunshine Video 3'
sudo ufw allow 5353/udp comment 'mDNS'

# Local network
sudo ufw allow from 192.168.0.0/16 comment 'Local Network'

sudo ufw reload
```

### Sunshine Configuration (`~/.config/sunshine/sunshine.conf`)

```ini
origin_web_ui_allowed = lan
upnp = on
```

---

## 3. KMS Capture Setup (Wayland)

### Problem

`Error: Failed to gain CAP_SYS_ADMIN` - KMS capture not working on Wayland.

### Solution

Set capabilities on the Sunshine binary:

```bash
sudo setcap cap_sys_admin+p $(readlink -f $(which sunshine))
```

Or for custom install:

```bash
sudo setcap cap_sys_admin+p ~/.local/bin/sunshine
```

### Alternative: Use sunshine-kms service

The logs recommend using `sunshine-kms` service instead of regular `sunshine` service for KMS capture. Check Sunshine documentation for setup.

---

## 4. Video Scaling Errors

### Problem

```
Error: Couldn't scale frame: Invalid argument
Error: Could not convert image
```

### Causes

1. **Resolution mismatch**: Monitor is 2560x1440 but capture is 1920x1080
2. **DMA-BUF format issues**: XDG portal returning incompatible buffer formats
3. **Color space conversion errors**: NVENC expecting different format

### Potential Fixes

1. **Match resolutions**: Set monitor to 1920x1080 or configure Sunshine to capture at native resolution
2. **Try different capture method**: Switch between XDG Portal, KMS, or NvFBC
3. **Check NVIDIA driver**: Ensure latest drivers with proper DMA-BUF support
4. **Set encoder color space**: Configure encoder to match captured format

### In Web UI, check

- Video > Encoder: `nvenc`
- Video > Capture: Try `KMS` or `XDG Portal`
- Video > Resolution: Match or lower than monitor

---

## 5. System Requirements

### User Groups

```bash
# Add user to required groups
sudo usermod -aG input $USER
sudo usermod -aG video $USER
sudo usermod -aG render $USER
```

### Service Setup

```bash
# Create systemd override for custom binary
mkdir -p ~/.config/systemd/user/sunshine.service.d
cat > ~/.config/systemd/user/sunshine.service.d/override.conf << 'EOF'
[Service]
ExecStart=
ExecStart=/home/$USER/.local/bin/sunshine
EOF

# Enable and start
systemctl --user daemon-reload
systemctl --user enable sunshine
systemctl --user start sunshine
```

---

## 6. mDNS/Avahi Debugging

### Check Broadcasting

```bash
# Check if Sunshine is broadcasting
avahi-browse -r _nvstream._tcp -t

# Should show:
# hostname = [hostname.local]
# address = [192.168.x.x]
# port = [47989]
```

### Manual Connection

If mDNS doesn't work (router blocking), add host manually:

1. Open Moonlight client
2. Add host: `192.168.x.x`
3. Pair with PIN from Web UI

---

## 7. Debugging Commands

```bash
# Check service status
systemctl --user status sunshine

# View logs
journalctl --user -u sunshine -f

# Check open ports
ss -tulnp | grep sunshine

# Check mDNS
avahi-browse -a -t | grep nvstream

# Test Web UI
curl -sk https://localhost:47990 | head -5

# Check capabilities
getcap $(readlink -f ~/.local/bin/sunshine)

# Check groups
groups $USER | grep -E "input|video|render"
```

---

## 8. Files Created

| File | Purpose |
| ------ | --------- |
| `~/setup-sunshine-ufw.sh` | UFW firewall setup script |
| `~/.config/sunshine/sunshine.conf` | Sunshine configuration |
| `~/.config/systemd/user/sunshine.service.d/override.conf` | Systemd service override |
| `~/0001-fix-Linux-build-compatibility-for-Boost-1.89.patch` | Build fix patch |

---

## 9. Key Learnings Summary

1. **Boost 1.89+ requires code changes** - Many API changes from older Boost versions
2. **Windows-only code needs `#ifdef _WIN32`** - Playnite, VDISPLAY, display_helper are Windows-only
3. **UDP ports are critical** - TCP alone won't work; video streams over UDP
4. **UFW blocks by default** - Must explicitly allow all Sunshine ports
5. **KMS capture needs CAP_SYS_ADMIN** - Set capabilities or use sunshine-kms service
6. **mDNS may be blocked by router** - Manual IP connection works around this
7. **Resolution mismatch causes scaling errors** - Match capture to display resolution

---

## 10. References

- [Sunshine Documentation](https://docs.lizardbyte.dev/projects/sunshine/latest/)
- [Vibeshine GitHub](https://github.com/Nonary/vibeshine)
- [Moonlight Game Streaming Ports](https://portforward.com/moonlight-game-streaming/)
- [Sunshine Getting Started](https://docs.lizardbyte.dev/projects/sunshine/latest/md_docs_2getting__started.html)

---

## 11. Virtual Display Setup (EDID Method)

> **Preferred current setup:** On Linux 7.1 or newer, native package hooks and
> `vibeshine-drm-setup.service` attempt to build or register the packaged `vibeshine_drm` module.
> Run `sudo /usr/libexec/vibeshine/vibeshine-drm-install install` to install or retry it manually,
> then run `sudo systemctl enable --now vibeshine-vkms.service` to provision four dormant managed
> private outputs. The privileged helper always remains under the fixed, root-owned
> `/usr/libexec/vibeshine` path, independent of the application install prefix.
> The reusable DRM source, installer, connector broker, and systemd templates are owned by the
> `third-party/libvirtualdisplay` submodule. Vibeshine owns the package wiring and its
> KScreen/session/capture policy; do not duplicate the driver under `packaging/linux`.
> These outputs advertise HDR10 (BT.2020, PQ, and static HDR metadata) and expose 10-bit connector
> and plane support. Managed HDR capture uses direct DRM/KMS so the 10-bit scanout reaches the
> encoder; KWin ScreenCast remains the recommended SDR path. If the module cannot be built or
> loaded, managed virtual displays remain unavailable rather than using CPU-backed stock VKMS.
> The installer signs and verifies each module automatically. Stock Arch and
> CachyOS kernels permit an untrusted external signature with the normal module
> taint. Strict signature enforcement requires shim/MOK enrollment plus
> MOK-list trust; an `sbctl` EFI owner key is not a Linux module key. The remainder
> of this section documents the legacy forced-EDID method for a physical connector.

### Problem

Need to stream without physical monitor, or stream while monitor is off.

### Solution: Dummy Plug + EDID Override

The reliable solution on this NVIDIA + KDE Wayland machine is a hybrid setup:

1. A dummy plug on `HDMI-A-2` provides the physical connected signal
2. `drm.edid_firmware=HDMI-A-2:edid/samsung-q800t-hdmi2.1` overrides the dummy plug's capabilities
3. Sunshine targets `output_name = HDMI-A-2`

This matters because the dummy plug alone may not advertise the desired modes, while the custom Samsung EDID does.

### Step 1: Find Available Output

```bash
for p in /sys/class/drm/*/status; do con=${p%/status}; echo -n "${con#*/card?-}: "; cat $p; done
# Look for "disconnected" outputs
```

### Step 2: Download EDID File

```bash
sudo mkdir -p /usr/lib/firmware/edid

# Option A: Use existing monitor's EDID
sudo cat /sys/class/drm/card1-HDMI-A-1/edid > /tmp/monitor.bin
sudo cp /tmp/monitor.bin /usr/lib/firmware/edid/virtual-display.bin

# Option B: Download 4K 120Hz HDR EDID (samsung-q800t-hdmi2.1)
curl -sL "https://git.linuxtv.org/v4l-utils.git/plain/utils/edid-decode/data/samsung-q800t-hdmi2.1" -o /tmp/samsung-q800t-hdmi2.1
sudo cp /tmp/samsung-q800t-hdmi2.1 /usr/lib/firmware/edid/
```

### Step 3: Configure Kernel Parameters

#### For GRUB

```bash
sudo nano /etc/default/grub
# Add to GRUB_CMDLINE_LINUX:
drm.edid_firmware=HDMI-A-2:edid/samsung-q800t-hdmi2.1

sudo update-grub
```

#### For Limine (CachyOS)

```bash
sudo nano /etc/default/limine
# Keep the EDID override:
KERNEL_CMDLINE[default]+=drm.edid_firmware=HDMI-A-2:edid/samsung-q800t-hdmi2.1
```

Do not add `video=HDMI-A-2:e` on this machine. It triggered KWin
`GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT` failures. Also avoid `video=HDMI-A-1:e`,
which created a ghost `HDMI-A-1` display at `1024x768`.

### Step 4: Add EDID to Initramfs

```bash
sudo nano /etc/mkinitcpio.conf
# Add to FILES:
FILES=(/usr/lib/firmware/edid/samsung-q800t-hdmi2.1)

sudo mkinitcpio -P
```

### Step 5: Configure Sunshine

In Sunshine Web UI (<https://localhost:47990>):

1. Go to **Configuration > Audio/Video**
2. Set **Output Name** to the virtual display (e.g., `HDMI-A-2`)
3. Or edit `~/.config/sunshine/sunshine.conf`:

```ini
output_name = HDMI-A-2
```

### Step 6: Reboot

```bash
sudo reboot
```

### Verify Virtual Display

```bash
# Check if virtual display is detected
xrandr --query | grep connected
# or
cat /sys/class/drm/card*/status
```

### Alternative Methods

#### Headless Sway (Dynamic Resolution)

- Runs separate Wayland compositor for streaming
- Dynamic resolution matching to client
- See: <https://github.com/daaaaan/sunshine-headless-sway>

#### Dummy Display Script (evtest)

- Automated toggle with physical display
- See: <https://github.com/TheRealHoobi/Sunshine-Dummy-Display-for-linux>

---

## 12. Auto-Login Setup (SDDM)

### Disable Login Screen

```bash
sudo nano /etc/sddm.conf
```

Add:

```ini
[Autologin]
User=$USER
Session=plasma
```

---

## 13. Passwordless Sudo (Optional)

### Full Passwordless Sudo

```bash
echo "$USER ALL=(ALL) NOPASSWD: ALL" | sudo tee /etc/sudoers.d/$USER
```

### Specific Commands Only

```bash
echo "$USER ALL=(ALL) NOPASSWD: /usr/bin/ufw, /usr/bin/setcap, /usr/bin/mkinitcpio" | sudo tee /etc/sudoers.d/sunshine-commands
```

---

## 14. Complete Setup Summary

After all steps, you should have:

| Component | Status | Verification |
| ----------- | -------- | -------------- |
| Vibeshine binary | Installed | `which sunshine` |
| UDP ports | Open | `sudo ufw status` |
| CAP_SYS_ADMIN | Set | `getcap $(which sunshine)` |
| User groups | Added | `groups $USER` |
| Dummy-plug display | Configured | `xrandr --query` |
| Auto-login | Enabled | `/etc/sddm.conf` |
| Sunshine service | Running | `systemctl --user status sunshine` |

### Quick Test

1. Open Moonlight on client device
2. Connect to host (auto-discover or manual IP)
3. Enter PIN from <https://localhost:47990>
4. Stream!

---

## 15. Troubleshooting

### No video received

1. Check UDP ports: `sudo ufw status | grep udp`
2. Check Sunshine logs: `journalctl --user -u sunshine -f`
3. Verify virtual display: `xrandr --query`

### "Failed to gain CAP_SYS_ADMIN"

```bash
sudo setcap cap_sys_admin+p $(readlink -f $(which sunshine))
```

### Scaling errors

1. Match Sunshine resolution to virtual display
2. Try different capture method (KMS vs XDG Portal)
3. Check NVIDIA driver version

### Virtual display not detected

1. Verify EDID file in initramfs: `lsinitcpio /boot/initramfs-linux.img | grep edid`
2. Check kernel parameters: `cat /proc/cmdline`
3. Try different output port
4. **Critical**: If using Limine bootloader, kernel params may be wiped on kernel update — see §16

---

## 16. Boot Parameter Persistence (Limine Bootloader)

### Problem

On CachyOS/Arch with Limine bootloader, running `mkinitcpio -P` (e.g. after updating EDID in initramfs) or kernel package hooks can trigger `limine-entry-tool`, which **overwrites** `limine.conf` and strips custom kernel parameters unless they are stored in the persistent source config.

### Symptom

- `cat /proc/cmdline` is missing `drm.edid_firmware` after reboot
- HDMI-A-2 no longer appears in `kscreen-doctor -o`
- Sunshine logs show connector ID 133 (physical) instead of 140 (virtual)

### Fix: Use `/etc/default/limine` (Recommended)

Create or edit `/etc/default/limine` with `KERNEL_CMDLINE[default]+=` to append params:

```bash
sudo tee /etc/default/limine << 'EOF'
ESP_PATH="/boot"
KERNEL_CMDLINE[default]+="quiet nowatchdog splash rw rootflags=subvol=/@ root=UUID=<YOUR-UUID>"
KERNEL_CMDLINE[default]+=drm.edid_firmware=HDMI-A-2:edid/samsung-q800t-hdmi2.1
BOOT_ORDER="*, *lts, *fallback, Snapshots"
EOF
```

**Key:** Use `+=` to append, not `=` which replaces the entire cmdline.

Current working state on this machine:

- keep `drm.edid_firmware=HDMI-A-2:edid/samsung-q800t-hdmi2.1`
- do not use `video=HDMI-A-2:e`
- do not use `video=HDMI-A-1:e`
- rely on the dummy plug for the actual connected signal on `HDMI-A-2`

### Alternative: `/etc/kernel/cmdline`

`limine-entry-tool` also reads `/etc/kernel/cmdline` if it exists:

```bash
sudo tee /etc/kernel/cmdline << 'EOF'
quiet nowatchdog splash drm.edid_firmware=HDMI-A-2:edid/samsung-q800t-hdmi2.1 rw rootflags=subvol=/@ root=UUID=<YOUR-UUID>
EOF
```

---

## 17. Custom EDID Resolution (Patching Binary EDID)

### Problem

The stock Samsung Q800T EDID (used for virtual display) only advertises `2560x1440@120` as its highest non-4K mode. Streaming to a Lenovo Y700 tablet (native `2560x1600`) meant the virtual display never offered that resolution.

### Solution: Patch the EDID binary

The EDID DTD (Detailed Timing Descriptor) is an 18-byte structure. Replace the `2560x1440@120` DTD with a `2560x1600@120` CVT Reduced Blanking entry:

```python
#!/usr/bin/env python3
# Patch EDID: replace 2560x1440@120 with 2560x1600@120 (CVT-RB)
# CVT-RB modeline: 552.75 2560 2608 2640 2720 1600 1603 1609 1694 +hsync -vsync

old_dtd = bytes.fromhex('6fc200a0a0a0555030203500501d7400001a')  # 2560x1440@120
new_dtd = bytes.fromhex('ebd700a0a0405e6030203600501d7400001a')  # 2560x1600@120 RB

data = bytearray(open('/usr/lib/firmware/edid/samsung-q800t-hdmi2.1', 'rb').read())
i = 0
while i <= len(data) - 18:
    if data[i:i+18] == old_dtd:
        data[i:i+18] = new_dtd
    i += 1

# Recalculate checksums for each 128-byte block
for block in range(len(data) // 128):
    offset = block * 128
    s = sum(data[offset:offset+127]) % 256
    data[offset+127] = (256 - s) % 256

open('/usr/lib/firmware/edid/samsung-q800t-hdmi2.1', 'wb').write(data)
```

After patching, regenerate initramfs: `sudo mkinitcpio -P`

### Key numbers

| Field | Value |
| ------- | ------- |
| Pixel clock | 552.75 MHz (fits in EDID 1.3's 655 MHz max) |
| CVT modeline | `552.75 2560 2608 2640 2720 1600 1603 1609 1694 +hsync -vsync` |
| Old DTD hex | `6fc200a0a0a0555030203500501d7400001a` |
| New DTD hex | `ebd700a0a0405e6030203600501d7400001a` |

### Verify

```bash
edid-decode /usr/lib/firmware/edid/samsung-q800t-hdmi2.1 2>/dev/null | grep 'DTD 2'
# Expected: DTD 2:  2560x1600  119.96 Hz  16:10   203.217 kHz    552.750000 MHz
```

---

## 18. Virtual Display Switching: global_prep_cmd vs ExecStartPre

### Architecture

There are two distinct moments to switch displays:

| Moment | Mechanism | Use |
|--------|-----------|-----|
| Service start (boot) | `ExecStartPre` in systemd override | Enable virtual display at boot so Sunshine can detect it |
| Client connect/disconnect | `global_prep_cmd` in `sunshine.conf` | Switch to virtual on connect, restore physical on disconnect |

Both are needed. `ExecStartPre` ensures HDMI-A-2 is active when Sunshine starts and scans displays. `global_prep_cmd` handles the per-stream lifecycle.

### global_prep_cmd format

```ini
# sunshine.conf
global_prep_cmd = [{"do":"/path/to/switch-to-virtual.sh","undo":"/path/to/switch-to-physical.sh"}]
```

- `do` runs when a client **connects** (before stream starts)
- `undo` runs when the **last client disconnects** (after stream ends)
- If `do` exits non-zero, stream is aborted

### switch-to-virtual.sh

```bash
#!/bin/bash
export WAYLAND_DISPLAY=wayland-0
export XDG_RUNTIME_DIR=/run/user/1000
export DISPLAY=:0
export DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus

kscreen-doctor "output.HDMI-A-2.enable" "output.HDMI-A-2.primary" "output.HDMI-A-1.disable" 2>&1

# Set correct resolution (mode ID varies — look it up dynamically)
sleep 1
MODE_ID=$(kscreen-doctor -o 2>/dev/null | grep -oP '\d+:2560x1600@120\.\d+' | head -1 | cut -d: -f1)
if [ -n "$MODE_ID" ]; then
    kscreen-doctor "output.HDMI-A-2.mode.$MODE_ID" 2>&1
fi
```

### switch-to-physical.sh

```bash
#!/bin/bash
export WAYLAND_DISPLAY=wayland-0
export XDG_RUNTIME_DIR=/run/user/1000
export DISPLAY=:0
export DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus

kscreen-doctor "output.HDMI-A-1.enable" "output.HDMI-A-1.primary" "output.HDMI-A-2.disable" 2>&1
```

### systemd override

```ini
# ~/.config/systemd/user/sunshine.service.d/override.conf
[Service]
ExecStart=
ExecStartPre=/bin/sleep 5
ExecStartPre=/bin/bash -c 'export WAYLAND_DISPLAY=wayland-0 XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus DISPLAY=:0 && kscreen-doctor output.HDMI-A-2.enable output.HDMI-A-2.primary output.HDMI-A-1.disable 2>/dev/null; sleep 2; MODE_ID=$(kscreen-doctor -o 2>/dev/null | grep -oP "\\d+:2560x1600@120\\.\\d+" | head -1 | cut -d: -f1); [ -n "$MODE_ID" ] && kscreen-doctor "output.HDMI-A-2.mode.$MODE_ID" 2>/dev/null; true'
ExecStart=/home/$USER/.local/bin/sunshine
ExecStopPost=/bin/bash -c 'export WAYLAND_DISPLAY=wayland-0 XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus DISPLAY=:0 && kscreen-doctor output.HDMI-A-1.enable output.HDMI-A-1.primary output.HDMI-A-2.disable 2>/dev/null'
```

---

## 19. Audio Crackling Fix: PipeWire Quantum Mismatch

### Root Cause

Vibeshine reads audio using PulseAudio's `pa_simple` API with `fragsize = frame_size * channels * sizeof(float)`.

- Sunshine's audio frame size = `packetDuration * sampleRate / 1000` = `5ms * 48000 / 1000` = **240 samples**
- PipeWire's default quantum was **1024 samples** (~21ms)
- `pa_simple_read()` blocks until `fragsize` bytes are available, but PipeWire delivers data in 1024-sample chunks
- This misalignment causes timing jitter and buffer underruns → **crackling artifacts**

### Fix: Set PipeWire quantum to 240

```bash
mkdir -p ~/.config/pipewire/pipewire.conf.d
cat > ~/.config/pipewire/pipewire.conf.d/99-sunshine-audio.conf << 'EOF'
context.properties = {
    default.clock.rate = 48000
    # Match Sunshine's 5ms audio frame (240 samples @ 48kHz)
    default.clock.quantum = 240
    default.clock.min-quantum = 240
    default.clock.max-quantum = 2048
}
EOF
systemctl --user restart pipewire pipewire-pulse
```

### Verify

```bash
pw-metadata -n settings 2>/dev/null | grep quantum
# Expected: clock.quantum = '240'
```

---

## 20. Audio Config: virtual_sink vs audio_sink

### Difference

| Setting | Behaviour |
|---------|-----------|
| `audio_sink = <name>` | Capture from an existing sink's monitor. Host audio is NOT muted. You manage the sink yourself. |
| `virtual_sink = <name>` | Sunshine creates the virtual null-sink, sets it as system default, captures from its monitor, and restores host audio on disconnect. |

### Recommendation: use `virtual_sink`

```ini
# ~/.config/sunshine/sunshine.conf
virtual_sink = sink-sunshine-stereo
```

Sunshine will create `sink-sunshine-stereo` (float32le, 2ch, 48kHz) via PulseAudio's `module-null-sink` and manage its lifecycle. No manual sink setup needed.

### How Vibeshine creates the sink (source reference)

In `src/platform/linux/audio.cpp`:

```cpp
// Format: PA_SAMPLE_FLOAT32, 48000 Hz, 2ch (stereo) or 6/8ch (surround)
pa_sample_spec ss {PA_SAMPLE_FLOAT32, sample_rate, (std::uint8_t) channels};
// fragsize matches Sunshine's frame size exactly
pa_buffer_attr pa_attr = { .fragsize = uint32_t(frame_size * channels * sizeof(float)) };
```

The virtual sink runs at `float32le` — PipeWire handles format conversion to your physical audio device automatically.

---

## 21. CUDA Build on Arch Linux

### Install CUDA

```bash
sudo pacman -S cuda
# CUDA installs to /opt/cuda
```

### Build with CUDA

```bash
cmake .. \
  -DCMAKE_INSTALL_PREFIX=~/.local \
  -DSUNSHINE_ENABLE_CUDA=ON \
  -DCUDA_TOOLKIT_ROOT_DIR=/opt/cuda
cmake --build . --parallel
```

### Verify CUDA symbols in binary

```bash
nm ~/.local/bin/sunshine | grep -i cuda | head -5
# Should show CUDA symbols if compiled correctly
```

### Set capabilities after install

```bash
sudo setcap cap_sys_admin+p ~/.local/bin/sunshine
# Verify
getcap ~/.local/bin/sunshine
# Expected: /home/user/.local/bin/sunshine cap_sys_admin=p
```

---

## 22. Complete Working Configuration

### System Setup Summary (Arch Linux / CachyOS, NVIDIA, Wayland/KDE)

#### Hardware

- Host GPU: NVIDIA RTX 3080 Ti, Driver 590.48.01
- Physical monitor: Samsung LS27A600U (HDMI-A-1), 2560x1440@75Hz
- Dummy plug target: HDMI-A-2 with custom Samsung EDID override, 2560x1600@120Hz
- Streaming target: Lenovo Y700 tablet, 2560x1600, 120Hz

#### `~/.config/sunshine/sunshine.conf`

```ini
# Network
origin_web_ui_allowed = lan
upnp = on

# Display - stream to virtual display
output_name = HDMI-A-2
adapter_name = /dev/dri/renderD128

# FPS
fps = [30, 60, 90, 120]

# Audio - Sunshine manages virtual sink lifecycle
virtual_sink = sink-sunshine-stereo

# Encoder
encoder = nvenc
capture = kms
nvenc_preset = 1
nvenc_twopass = disabled
nvenc_latency_over_power = enabled
hevc_mode = 2

# Streaming
minimum_fps_target = 30
fec_percentage = 40
max_bitrate = 80000

# Display switching on client connect/disconnect
global_prep_cmd = [{"do":"/home/$USER/.config/sunshine/scripts/switch-to-virtual.sh","undo":"/home/$USER/.config/sunshine/scripts/switch-to-physical.sh"}]
```

#### `/etc/default/limine` (persistent boot params)

```bash
ESP_PATH="/boot"
KERNEL_CMDLINE[default]+="quiet nowatchdog splash rw rootflags=subvol=/@ root=UUID=<UUID>"
KERNEL_CMDLINE[default]+=drm.edid_firmware=HDMI-A-2:edid/samsung-q800t-hdmi2.1
BOOT_ORDER="*, *lts, *fallback, Snapshots"
```

#### `~/.config/pipewire/pipewire.conf.d/99-sunshine-audio.conf`

```ini
context.properties = {
    default.clock.rate = 48000
    default.clock.quantum = 240
    default.clock.min-quantum = 240
    default.clock.max-quantum = 2048
}
```

#### `/etc/mkinitcpio.conf` (EDID in initramfs)

```
FILES=(/usr/lib/firmware/edid/samsung-q800t-hdmi2.1)
```
