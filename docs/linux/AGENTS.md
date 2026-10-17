# Vibeshine Linux Machine-Service Guide

This document describes the supported Linux deployment. The repository-level
`AGENTS.md` remains authoritative for the exact build, test, staging, and host
installation commands.

## Ownership model

Vibeshine follows the normal machine-wide Linux layout:

- `/usr/bin/vibeshine`, `/usr/libexec/vibeshine`, and
  `/usr/share/vibeshine` are immutable, root-owned program files.
- `/etc/vibeshine` is root-owned administrator policy. Ordinary desktop and
  greeter users must not be able to change it.
- `/var/lib/vibeshine` is persistent machine state, owned only by the
  unprivileged `vibeshine` service account and mode `0700`.
- `/var/lib/vibeshine/logs/vibeshine-<timestamp>.log` contains persistent
  host logs, owned by the service account with mode `0600` in a `0700`
  directory. The logger retains at most 30 launches and 10 MiB per launch.
  Startup readiness ignores logs that existed before the current host launch.
- `/run/vibeshine` contains short-lived root-created coordination records.
- User homes are neither the authoritative configuration store nor a runtime
  dependency after a one-time legacy migration.

Do not grant write access to `/usr/share/vibeshine`, add ordinary users to the
service group, or restore the old per-user service design. Do not put file
capabilities on the public executable or its client helper.

## Runtime trust boundary

`vibeshine-session-controller.service` is the only login-session authority. It
observes logind and accepts only the active, local, seat0 KDE Wayland desktop
or greeter session. It never activates a session, mutates PAM, writes a user's
environment, or keeps a stream alive across a login transition. A transition
stops the machine host and its generation-bound applications before binding a
fresh session. Disconnect and reconnect is intentional.

The controller writes a root-owned, `root:vibeshine` mode `0640` session
record. `vibeshine.service` runs as the dedicated `vibeshine` account and owns
the network protocol, machine configuration, and persistent state. Its
capability-free supervisor invokes a distinct root-owned, `root:vibeshine`
mode `0750` private host inode with only `CAP_SYS_ADMIN` and `CAP_SYS_NICE` in
the file-permitted set. The loader and parser enter with effective,
inheritable, and ambient sets empty; the literal first Linux statement verifies
that boundary and sets `no_new_privs` before configuration or logging.

Session-specific display, PipeWire, provider, and application operations go
through the root-owned `SOCK_SEQPACKET` socket. The controller alone opens the
static socket after publishing a valid binding. The root-only mode `0700`
broker carries only permitted `CAP_SETUID`, `CAP_SETGID`, and `CAP_KILL`; it
enters with effective/inheritable/ambient sets empty and raises an exact
effective set only around identity drop or cross-UID cancellation. The broker
accepts only the exact service UID/GID, validates the current root session
record and generation, authorizes semantic operations, drops to the selected
session identity, clears capabilities, and sets `no_new_privs`. Broker workers
and launched application scopes must be cancelled during every session
transition and package lifecycle operation. Each application scope runs the
capability-free `vibeshine-app-supervisor`; a broker-worker-owned watchdog pipe
forces bounded descendant cleanup even if the worker or broker is killed.

KWin creates the session's Xwayland display and authority file after the user
manager has already started it. A native, unprivileged `ExecStartPost` helper
reads those exact generated arguments from the session KWin process, validates
the runtime sockets and authority file, and publishes `WAYLAND_DISPLAY`,
`DISPLAY`, and `XAUTHORITY` through the standard D-Bus activation environment
command before the desktop KWin unit is considered started. Publication failure
is logged but kept nonfatal to the compositor; session readiness must therefore
reject missing display credentials. The Wayland-only greeter unit does not use
this Xwayland helper. The session controller remains a passive observer and
must not mutate the user's environment.

Provider discovery uses `/usr/libexec/vibeshine/vibeshine-provider-scan`. It
runs as the selected unprivileged session user and returns a bounded, path-free
description to the machine host. Separate numeric-ID artwork requests convert
local covers under that same session identity and return bounded PNG bytes to
the service-owned cache; user artwork paths never cross into the host. Linux always enables Steam and never launches
the Windows-only Playnite integration.

Stream-owned Steam launch policy uses the semantic `steam-direct` broker
operation. The broker accepts only a catalog-authorized numeric AppID and
bounded policy values, enters the selected desktop UID, then executes the
capability-free `/usr/libexec/vibeshine/vibeshine-steam-launch`. Only that
unprivileged helper reads Steam paths or launch options; incomplete metadata
must fail instead of falling back to the already-running Steam process.

The default Steam Big Picture open/close commands are fixed broker actions.
Their exact shipped command strings map to fixed Steam URIs after desktop
identity and endpoint validation, without a shell or command-manifest entry.
HDR streams use the `app-wayland-hdr` verb for the same catalog commands; Big
Picture still maps those two strings to the same helper. The helper runs in
the selected desktop session, matching other application launches: the broker
namespace cannot start Steam, write the session baseline, or see the user's
games. Fresh installations can have an empty administrator command manifest
before the host creates its default application catalog. Arbitrary application
commands still require administrator authorization; upgrades preserve that
policy rather than automatically trusting newly saved commands.

## Legacy profile migration

Migration is one-time and fail-closed. Root creates a private staging parent,
then `vibeshine-profile-import` drops permanently to the source user before it
opens or traverses the user's legacy profile. The importer uses confined
`openat2` resolution, rejects links and mount crossings, accepts only
directories and regular files, and enforces depth, count, byte, and time
limits. Root validates and atomically publishes only the staged copy; it must
never recursively copy a live user-controlled tree.

The migration retains existing machine identity, credentials, pairing state,
configuration, applications, and covers where valid. Policy and command
authorization remain administrator-controlled. Use the explicit
`vibeshine-machine-host reset` operation only when an administrator intends to
erase machine state; package removal does not erase it, while package purge
does.

## Package lifecycle

DEB, Arch, and RPM installations must contain the controller, socket, broker,
application supervisor, profile importer, provider scanner, Steam launcher,
machine host, KWin session-environment helper and desktop drop-in, and system units. Before
replacing files, lifecycle hooks close socket admission, stop all broker
instances, stop the controller and host, perform controller cleanup, and prove
that no worker, host cgroup, or trusted session record remains. First install
must also succeed when the managed virtual-display pool has never existed.

After installation, both `/usr/bin/vibeshine` and
`/usr/libexec/vibeshine/vibeshine-session-exec` must report an empty `getcap`.
The private host/broker must have only their exact permitted sets and private
modes described above. Only the controller is enabled; it owns the static
socket and starts the host after binding an authoritative session.

## Managed display and readiness

Desktop restoration uses a serialized background dispatcher and the existing
generation-bound `vibeshine-session-exec` display helper. Immediate restores,
delayed restores and persistence resets return after request admission; their
boolean result does not assert that the compositor has completed restoration.
New display ownership supersedes queued restore generations. The worker checks
capture and retained Remote Monitor ownership under the lifecycle gate before
mutating outputs, preserves the saved topology on failure, and clears reset
state only after restoration succeeds.

The Linux desktop baseline is saved in the service-owned auxiliary state before
private connector hotplug. Its payload is schema-validated and bound to the
selected session UID and role; another user's or greeter's baseline is ignored.
Idle startup baselines remain unarmed: physical-only streams and idle settings
changes preserve the user's current layout. Private display acquisition saves
restore intent before changing connectors; successful restoration clears that
intent, including for always-connected explicit outputs. A genuinely idle
desktop refreshes the baseline before the snapshot gate, so old failed restores
do not override newly disabled monitors. Restart recovery
uses the same asynchronous, capture-verified handoff and retires orphan managed
connectors only after a distinct saved guard is ready. Missing/unusable saved
intent can fall back only to currently enabled physical outputs. If every
physical monitor is disabled and no saved baseline survives, the private image
is retained: recovering an older, already-orphaned desktop requires an operator
to enable the intended physical monitor first.

The session broker gives KScreen five seconds, then kills/reaps its helper
before acknowledging cancellation. Cancelled display-apply requests still
report unknown compositor completion, since killing a D-Bus client does not
retract an already delivered mutation. The host allows ten seconds for the reply;
if mutation completion cannot be confirmed it refuses further display mutations
until host restart. Failed read-only queries do not fence later mutations.
Restore requests have a thirty-second admission budget beginning at worker execution, including waiting for lifecycle/display locks. Each helper
operation reserves its full safe reply interval before starting. Shutdown
closes mutation admission, cancels queued
machine-host restores, and joins the owned worker before platform teardown.
Standalone shutdown drains its final restore. Validate real topology and Web UI
responsiveness across suspend/resume before calling an installed fix complete.

The privileged virtual-display helpers and units use fixed root-owned `/usr`
paths. `vibeshine-drm-setup.service` rebuilds the installed module when its
source fingerprint changes, but cannot replace a module already used by the
compositor. Compare the installed `modinfo` version with
`/sys/module/vibeshine_drm/version` and reboot when they differ.

On this KDE/Wayland/NVIDIA host, keep `capture = kms`. A healthy deployment
requires the event-driven Vibeshine DRM capture message and successful H.264
encoder discovery; HEVC and AV1 are reported when the GPU supports them but are
not required for readiness. Unit activity, TCP listeners, or a reachable Web
UI alone are not proof that remote display works. Test both the greeter and the
desktop after a reboot, expecting the greeter stream to disconnect at login.

## Diagnostics

Inspect the system services, not the obsolete user unit:

```bash
sudo systemctl --no-pager --full status \
  vibeshine-session-controller.service vibeshine-session-exec.socket \
  vibeshine.service
sudo journalctl -u vibeshine-session-controller.service \
  -u vibeshine-session-exec@.service -u vibeshine.service \
  --since '-5 minutes' --no-pager
sudo stat -c '%U:%G:%a:%F %n' /usr/bin/vibeshine \
  /usr/libexec/vibeshine/vibeshine-app-supervisor \
  /etc/vibeshine/machine.conf /var/lib/vibeshine \
  /run/vibeshine/session.env
getcap /usr/bin/vibeshine /usr/libexec/vibeshine/vibeshine-session-exec \
  /usr/libexec/vibeshine/vibeshine-host \
  /usr/libexec/vibeshine/vibeshine-session-broker
ss -lntup | rg ':(47984|47989|47990|48010)\b'
```

Never restart the controller or host without warning the user: doing so
terminates the active stream.

---

# Appendix: Fork-local Arch/CachyOS host notes

These notes predate the upstream Linux machine-service rewrite above and are kept
because they document this fork's own reference host: building from source on
Arch/CachyOS, the dummy-plug/EDID capture setup, display switching, audio,
firewall, and diagnostics. The sections above remain authoritative for the
service model; this appendix remains authoritative for the fork's own build and
desktop-host configuration.

This file is automatically loaded by AI coding assistants (OpenCode, Claude Code, etc.) when working in this repository. It contains authoritative knowledge about building, configuring, and troubleshooting Vibeshine on Linux — specifically Arch Linux / CachyOS with NVIDIA GPU and Wayland.

For full details on every topic, see **`LEARNINGS.md`**. This file is the quick-reference distillation.

---

## Repository Context

- **What**: Vibeshine — a Sunshine fork by Nonary with CUDA/NVENC, virtual display, WebRTC, and Playnite integration
- **Branch**: `vibe` (main development), `fix/linux-build-boost-1.89` (Linux build fixes)
- **Binary**: Installed at `~/.local/bin/sunshine` (symlink → versioned binary)
- **Build dir**: `~/vibeshine-build/build/`
- **Config**: `~/.config/sunshine/sunshine.conf`

---

## 1. Building on Linux (Arch / CachyOS)

### Required packages

```bash
sudo pacman -S cmake ninja gcc cuda nvidia-utils libva libdrm \
    avahi miniupnpc openssl opus libpulse pipewire libevdev \
    libcap libnotify npm doxygen graphviz boost
```

### Build commands

```bash
cd ~/vibeshine-build
mkdir -p build && cd build
cmake .. \
  -DCMAKE_INSTALL_PREFIX=~/.local \
  -DSUNSHINE_ENABLE_CUDA=ON \
  -DCUDA_TOOLKIT_ROOT_DIR=/opt/cuda
cmake --build . --parallel
cmake --install .
```

### After install — set capabilities (required for KMS capture)

```bash
sudo setcap cap_sys_admin+p ~/.local/bin/sunshine
```

### Boost 1.89+ patches (already applied on `fix/linux-build-boost-1.89`)

If building on a fresh clone and seeing Boost errors:

| File | Fix |
| ------ | ----- |
| `src/boost_process_shim.h` | Add `#include <boost/process/v2/stdio.hpp>` and `<boost/process/v2/start_dir.hpp>` |
| `src/platform/linux/misc.cpp` | `v2::start_dir` → `v2::process_start_dir` |
| `src/process.cpp` | Wrap `display_helper_integration` in `#ifdef _WIN32` |
| `src/nvhttp.cpp` | Wrap `VirtualDisplayDriverReady` in `#ifdef _WIN32` |
| `src/config.cpp` | Wrap `apply_playnite()` in `#ifdef _WIN32` |
| `src/webrtc_stream.cpp` | Wrap WebRTC-only code in `#ifdef SUNSHINE_ENABLE_WEBRTC` |
| `third-party/Simple-Web-Server/CMakeLists.txt` | Remove `boost_system` (header-only in 1.89+) |

---

## 2. Virtual Display Setup

### Preferred managed virtual displays (Linux 7.1+)

Native Vibeshine installations include the `vibeshine_drm` source. Native package hooks and
`vibeshine-drm-setup.service` attempt to register it with DKMS or build it for the running kernel.
It targets the Linux 7.2 DRM APIs with a Linux 7.1 compatibility shim and provides a separate
`/sys/kernel/config/vibeshine-drm` namespace, so it can coexist with stock VKMS. Install (or retry)
the module and enable the four-output private pool with:

```bash
sudo /usr/libexec/vibeshine/vibeshine-drm-install install
sudo systemctl enable --now vibeshine-vkms.service
```

Installing a new module file does not replace an already loaded module. Compare
`modinfo -F version vibeshine_drm` with
`cat /sys/module/vibeshine_drm/version`; if they differ, reboot before testing
capture. Event-capable Vibeshine capture must log `Using event-driven KMS
capture`, not a fixed-rate fallback.

The privileged helper always remains at the fixed, root-owned
`/usr/libexec/vibeshine` path, even when the application binary uses a custom prefix.

The managed outputs advertise a deterministic HDR10 EDID with BT.2020, PQ/static HDR metadata,
8-16 bits per component, and 10-bit RGB plane formats. KDE Plasma/KWin and `kscreen-doctor` manage
their modes, layout, and HDR state. Vibeshine routes managed HDR capture through direct DRM/KMS so
the 10-bit scanout reaches VAAPI or NVENC; KWin ScreenCast remains recommended for SDR capture. If
the custom module cannot build or load, managed virtual displays remain unavailable. The helper
does not use stock VKMS because its CPU-backed scanout violates the managed-display latency
contract. Strict module-signature enforcement requires shim/MOK trust or a custom kernel key;
stock Arch and CachyOS kernels allow a signed external module with the normal module taint.

### Reference-host forced-EDID setup

The setup below records this repository's older Linux 6.19 reference host. It remains useful for a
physical dummy connector or a kernel that cannot run `vibeshine_drm`, but it is not required for the
managed pool on Linux 7.1+.

Vibeshine streams headlessly from `HDMI-A-2` using a dummy plug plus a custom EDID override loaded by the kernel at boot.

### How it works

1. A dummy plug on `HDMI-A-2` gives NVIDIA/KWin a stable connected signal
2. A custom EDID binary is embedded in the initramfs and applied with `drm.edid_firmware=HDMI-A-2:edid/<file>`
3. Sunshine is configured with `output_name = HDMI-A-2`
4. Optional `global_prep_cmd` hooks can switch displays, but the dummy plug makes headless boot reliable by itself

Do not add `video=HDMI-A-2:e` on this machine: it triggered KWin framebuffer failures. Also avoid `video=HDMI-A-1:e`, which created a ghost `HDMI-A-1` display at `1024x768`.

### EDID files

```text
/usr/lib/firmware/edid/samsung-q800t-hdmi2.1   # patched: 2560x1600@120 as DTD2
/usr/lib/firmware/edid/y700-virtual.bin         # same patch applied
```

Both are patched from the original Samsung Q800T EDID to replace `2560x1440@120` → `2560x1600@120` (CVT-RB, 552.75 MHz).

### CRITICAL: Boot parameter persistence (Limine)

**`mkinitcpio -P` wipes custom kernel params from `limine.conf`.**
The fix is `/etc/kernel/cmdline` — this file is the persistent source for `limine-entry-tool`:

```text
quiet nowatchdog splash drm.edid_firmware=HDMI-A-2:edid/samsung-q800t-hdmi2.1 rw rootflags=subvol=/@ root=UUID=<YOUR-UUID>
```

After any `mkinitcpio` run, verify: `sudo grep 'cmdline:' /boot/limine.conf | head -2`

### Display IDs (this machine)

- `HDMI-A-1` connector_id=133 → Physical Samsung LS27A600U, 2560x1440@75Hz
- `HDMI-A-2` connector_id=140 → Dummy-plug display with custom EDID, 2560x1600@120Hz

### `/etc/mkinitcpio.conf`

```bash
FILES=(/usr/lib/firmware/edid/samsung-q800t-hdmi2.1)
```

---

## 3. Display Switching on Stream Connect/Disconnect

### Architecture

```text
Boot              → ExecStartPre: enable HDMI-A-2, set mode
Client connects   → global_prep_cmd "do": switch-to-virtual.sh
Client disconnects → global_prep_cmd "undo": switch-to-physical.sh
Service stops     → ExecStopPost: restore HDMI-A-1
```

### `sunshine.conf` entry

```ini
global_prep_cmd = [{"do":"/home/$USER/.config/sunshine/scripts/switch-to-virtual.sh","undo":"/home/$USER/.config/sunshine/scripts/switch-to-physical.sh"}]
```

### Scripts location

```text
~/.config/sunshine/scripts/switch-to-virtual.sh
~/.config/sunshine/scripts/switch-to-physical.sh
```

The scripts use `kscreen-doctor` and dynamically look up mode IDs by resolution string (not hardcoded index, since mode IDs can shift between boots).

### Systemd service override

```text
~/.config/systemd/user/sunshine.service.d/override.conf
```

---

## 4. Audio Configuration

### PipeWire quantum — MUST match Sunshine's frame size

Sunshine reads audio in 5ms frames = **240 samples at 48kHz**.
Default PipeWire quantum (1024 samples) causes buffer mismatch → crackling.

```bash
# ~/.config/pipewire/pipewire.conf.d/99-sunshine-audio.conf
context.properties = {
    default.clock.rate = 48000
    default.clock.quantum = 240
    default.clock.min-quantum = 240
    default.clock.max-quantum = 2048
}
```

Verify: `pw-metadata -n settings 2>/dev/null | grep quantum`

### Use `virtual_sink` not `audio_sink`

```ini
# sunshine.conf — Sunshine creates and manages the sink lifecycle
virtual_sink = sink-sunshine-stereo
```

`virtual_sink` → Sunshine creates the null-sink, sets it as default, captures from it, restores on disconnect.
`audio_sink` → Sunshine captures from an existing sink but doesn't manage it.

### Audio format

The virtual sink is created as `float32le 2ch 48000Hz` (hardcoded in `src/platform/linux/audio.cpp`).
PipeWire handles conversion to your physical device format automatically.

---

## 5. Sunshine Configuration Reference

```ini
# ~/.config/sunshine/sunshine.conf (working config)

# Network
origin_web_ui_allowed = lan
upnp = on

# Display
output_name = HDMI-A-2          # Stable connector name for the dummy-plug target
adapter_name = /dev/dri/renderD128

# FPS
fps = [30, 60, 90, 120]

# Audio
virtual_sink = sink-sunshine-stereo

# Encoder (NVENC + KMS for lowest latency)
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

# Display switching
global_prep_cmd = [{"do":"/home/$USER/.config/sunshine/scripts/switch-to-virtual.sh","undo":"/home/$USER/.config/sunshine/scripts/switch-to-physical.sh"}]
```

Linux KMS accepts stable connector names such as `HDMI-A-2` directly. Prefer
connector names over numeric monitor indices because KDE/driver ordering can
change across boots.

---

## 6. Firewall (UFW)

```bash
sudo ufw allow 47984/tcp comment 'Sunshine RTSP'
sudo ufw allow 47989/tcp comment 'Sunshine GameStream'
sudo ufw allow 47990/tcp comment 'Sunshine Web UI'
sudo ufw allow 48010/tcp comment 'Sunshine Video'
sudo ufw allow 47998/udp comment 'Sunshine Video 1'   # CRITICAL
sudo ufw allow 47999/udp comment 'Sunshine Control'   # CRITICAL
sudo ufw allow 48000/udp comment 'Sunshine Video 2'   # CRITICAL
sudo ufw allow 48002/udp comment 'Sunshine Video 3'
sudo ufw allow 5353/udp  comment 'mDNS'
sudo ufw allow from 192.168.0.0/16 comment 'Local Network'
sudo ufw reload
```

UDP 47998/48000 are the most critical — without them, "no video received" error appears on client.

---

## 7. Common Diagnostics

```bash
# Service status and recent logs
systemctl --user status sunshine
journalctl --user -u sunshine -f

# Check which display Sunshine detected
journalctl --user -u sunshine | grep -E "connector|Monitor|HDMI"

# Check virtual display is present
kscreen-doctor -o | grep -E "Output:|enabled|2560"

# Check kernel loaded EDID
cat /proc/cmdline | grep edid
dmesg | grep -i "edid\|HDMI-A-2"

# PipeWire quantum
pw-metadata -n settings 2>/dev/null | grep quantum

# Audio sinks
pactl list sinks short

# Capabilities
getcap ~/.local/bin/sunshine

# mDNS discovery
avahi-browse -r _nvstream._tcp -t
```

---

## 8. Known Issues & Workarounds

| Issue | Cause | Fix |
| ------- | ------- | ----- |
| Virtual display gone after kernel update | `mkinitcpio` wipes limine.conf params | Create `/etc/kernel/cmdline` with full cmdline |
| Sunshine uses HDMI-A-1 instead of HDMI-A-2 | HDMI-A-2 not initialized at boot | Check `/proc/cmdline` for `drm.edid_firmware` |
| Audio crackling on tablet | PipeWire quantum mismatch with Sunshine's 5ms frames | Set quantum=240 in pipewire conf |
| "no video received" on client | UDP ports blocked | Open 47998, 47999, 48000 UDP in UFW |
| KMS capture "Failed to gain CAP_SYS_ADMIN" | Binary missing capability | `sudo setcap cap_sys_admin+p ~/.local/bin/sunshine` |
| Resolution still 2560x1440 after EDID patch | EDID not in initramfs or boot params missing | `sudo mkinitcpio -P`, verify `/proc/cmdline` |

---

## 9. Files That Matter

| File | Purpose |
| ------ | --------- |
| `~/.config/sunshine/sunshine.conf` | Main Sunshine config |
| `~/.config/systemd/user/sunshine.service.d/override.conf` | Systemd service customization |
| `~/.config/sunshine/scripts/switch-to-virtual.sh` | Enable virtual display on connect |
| `~/.config/sunshine/scripts/switch-to-physical.sh` | Restore physical display on disconnect |
| `~/.config/pipewire/pipewire.conf.d/99-sunshine-audio.conf` | PipeWire quantum tuning |
| `/etc/default/limine` or `/etc/kernel/cmdline` | Persistent kernel boot params (Limine) |
| `/usr/lib/firmware/edid/samsung-q800t-hdmi2.1` | Patched EDID (2560x1600@120 as DTD2) |
| `/etc/mkinitcpio.conf` | Must include EDID in `FILES=` |
| `~/vibeshine-build/LEARNINGS.md` | Full detailed learnings log |

---

## 10. System Info (Reference Machine)

| Component | Value |
| ----------- | ------- |
| OS | CachyOS (Arch Linux) |
| Kernel | linux-cachyos 6.19.5 |
| GPU | NVIDIA RTX 3080 Ti |
| Driver | 590.48.01 |
| CUDA | 13.1 (at /opt/cuda) |
| Display server | Wayland (KDE Plasma) |
| Bootloader | Limine |
| Init system | systemd |
| Audio | PipeWire 1.4.10 (PulseAudio compat) |
| Physical monitor | HDMI-A-1, Samsung LS27A600U, 2560x1440@75Hz |
| Dummy plug target | HDMI-A-2, 2560x1600@120Hz (custom EDID override) |
| Streaming target | Lenovo Y700 tablet, 2560x1600, 120Hz |
