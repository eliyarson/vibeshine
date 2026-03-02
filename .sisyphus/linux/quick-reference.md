# Quick Reference: Wine/Proton Debugging Commands

## Essential Commands

### Check Environment
```bash
wine --version                                          # Wine version
ls ~/.config/heroic/tools/proton/                       # Heroic Proton versions
ls /usr/share/steam/compatibilitytools.d/               # System Proton
ls ~/.local/share/umu/compatibilitytools/               # UMU Proton
```

### Run Game with Debug
```bash
# Basic
WINEPREFIX=/path/to/prefix wine game.exe 2>&1

# With DLL debug
WINEDEBUG=+loaddll wine game.exe 2>&1 | grep -iE "error|fail"

# With DLL override
WINEDLLOVERRIDES=version=n,b wine game.exe
```

### Process Management
```bash
# Check if game running
ps aux | grep -iE "game|Unity|GameAssembly" | grep -v grep

# Kill all Wine
pkill -9 -f wine; pkill -9 -f wineserver; pkill -9 -f proton
```

### Find Logs & Dumps
```bash
find ~ -name "Player.log" -mmin -10 2>/dev/null          # Unity logs
find ~ -name "*.dmp" -mmin -10 2>/dev/null               # Crash dumps
```

## Common DLL Overrides

| Issue | Override |
|-------|----------|
| TENOKE emulator | `WINEDLLOVERRIDES=version=n,b` |
| Goldberg emulator | `WINEDLLOVERRIDES=steam_api64=n,b` |
| Steam client | `WINEDLLOVERRIDES=steamclient64=n,b` |
| Multiple DLLs | `WINEDLLOVERRIDES=version=n,b;steamclient64=n,b` |

## Proton/UMU Launch

```bash
# UMU
export GAMEID=umu-APPID
export STORE=none
umu-run game.exe

# GE-Proton
export STEAM_COMPAT_DATA_PATH=/path/to/prefix
export STEAM_COMPAT_CLIENT_INSTALL_PATH=~/.steam/steam
export SteamAppId=APPID
~/.config/heroic/tools/proton/GE-Proton-latest/proton run game.exe
```

## Heroic Config Location

```
~/.config/heroic/GamesConfig/<uuid>.json     # Per-game settings
~/.config/heroic/sideload_apps/library.json  # Sideloaded games
~/.config/heroic/config.json                 # Global settings
```

## Install Gaming Dependencies (Arch/CachyOS)

```bash
sudo pacman -S cachyos-gaming-meta wine-staging \
    giflib lib32-giflib libpng lib32-libpng \
    gnutls lib32-gnutls libxcomposite lib32-libxcomposite \
    libxinerama lib32-libxinerama openal lib32-openal \
    libpulse lib32-libpulse vkd3d lib32-vkd3d
```
