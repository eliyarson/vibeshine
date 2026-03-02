# Linux Gaming & Wine/Proton Debugging Agents

This folder contains specialized agents for debugging Linux gaming issues, Wine/Proton compatibility, and game launcher problems (Heroic, Lutris, Steam).

---

## wine-debug

**Purpose:** Debug Wine/Proton game launch failures, Steam emulator issues, and Heroic launcher problems.

### Triggers
- Game not starting on Linux
- Wine/Proton errors
- Heroic Games Launcher issues
- Steam emulator (TENOKE, Goldberg, etc.) compatibility
- DLL override problems
- Graphics/audio issues in Wine

### Diagnostic Workflow

#### 1. Gather System Information
```bash
# Check Wine version
wine --version

# Check available Proton versions
ls ~/.config/heroic/tools/proton/
ls /usr/share/steam/compatibilitytools.d/
ls ~/.local/share/umu/compatibilitytools/

# Check installed gaming packages (CachyOS/Arch)
pacman -Qs wine
pacman -Qs proton
pacman -Qs dxvk
pacman -Qs vkd3d
```

#### 2. Check Game Configuration (Heroic)
```bash
# Heroic game configs are stored in:
~/.config/heroic/GamesConfig/<game-uuid>.json

# Sideloaded games library:
~/.config/heroic/sideload_apps/library.json

# Main Heroic config:
~/.config/heroic/config.json
```

#### 3. Identify Steam Emulator Type
```bash
# Check for TENOKE emulator (common in pirated games)
strings game_directory/steamclient64.dll | grep -i "TENOKE"

# Check for Goldberg emulator
strings game_directory/steamclient64.dll | grep -i "Goldberg"

# Check version.dll for emulator loader
file game_directory/version.dll
strings game_directory/version.dll | grep -i "steam"
```

#### 4. Run with Debug Output
```bash
# Basic Wine debug
cd "/path/to/game"
WINEPREFIX=/path/to/prefix wine game.exe 2>&1

# With DLL loading debug
WINEPREFIX=/path/to/prefix WINEDEBUG=+loaddll wine game.exe 2>&1 | grep -iE "error|fail|steam"

# With full process debug
WINEPREFIX=/path/to/prefix WINEDEBUG=+process,+loaddll wine game.exe 2>&1
```

### Common Issues & Solutions

#### Issue: Game exits immediately with no error
**Cause:** Steam emulator DLL not loading correctly

**Solution:** Use DLL overrides to force native emulator DLLs
```bash
# Try version.dll override first (TENOKE uses this)
WINEDLLOVERRIDES=version=n,b wine game.exe

# If that doesn't work, try steamclient override
WINEDLLOVERRIDES=steamclient64=n,b wine game.exe

# Try both
WINEDLLOVERRIDES=version=n,b;steamclient64=n,b wine game.exe
```

**Heroic Config:**
```json
{
  "enviromentOptions": [
    {
      "key": "WINEDLLOVERRIDES",
      "value": "version=n,b"
    }
  ]
}
```

#### Issue: SteamAPI_Init() failed / Steam not found
**Cause:** Steam emulator not properly configured

**Solutions:**
1. Ensure `steam_appid.txt` exists in game directory with correct app ID
2. Create `steam_settings/app_id.txt` with app ID
3. Install Goldberg emulator as alternative to TENOKE

#### Issue: RPC/OLE errors (0x80004002, etc.)
**Cause:** Wine prefix corruption or missing services

**Solution:** Create fresh Wine prefix
```bash
rm -rf /path/to/prefix
mkdir -p /path/to/prefix
WINEPREFIX=/path/to/prefix wineboot --init
```

#### Issue: libEGL warnings / GPU driver issues
**Cause:** Mesa/OpenGL configuration

**These warnings are usually harmless** - games still work despite them.

### Testing Multiple Configurations

Use this script to iterate through different Wine/Proton configurations:

```bash
#!/bin/bash

GAME_DIR="/path/to/game"
EXE="game.exe"
PREFIX="/path/to/prefix"

test_config() {
    local name="$1"
    local cmd="$2"
    local env_vars="$3"
    
    echo "=== Testing: $name ==="
    pkill -9 -f wine 2>/dev/null
    sleep 2
    
    cd "$GAME_DIR"
    export WINEPREFIX="$PREFIX"
    export $env_vars
    
    timeout 15 bash -c "$cmd" 2>&1 | tail -20
    
    sleep 2
    if ps aux | grep -iE "game.exe|GameAssembly|Unity" | grep -qv grep; then
        echo "*** SUCCESS: $name ***"
        return 0
    fi
    return 1
}

# Test configurations
test_config "Plain Wine" "wine $EXE" ""
test_config "Wine + version.dll override" "wine $EXE" "WINEDLLOVERRIDES=version=n,b"
test_config "UMU-Proton" "umu-run $EXE" "GAMEID=umu-XXXXX STORE=none"
test_config "GE-Proton" "~/.config/heroic/tools/proton/GE-Proton-latest/proton run $EXE" "SteamAppId=XXXXX"
```

### ProtonDB Reference

Always check ProtonDB for known working configurations:
- URL: `https://www.protondb.com/app/<appid>`
- Platinum/Gold ratings usually work with default Proton
- Check user reports for specific tweaks needed

### Key Learnings from Debugging Sessions

#### Dave the Diver (TENOKE emulator)
- **Issue:** Game exits immediately with exit code 53
- **Root Cause:** TENOKE's `version.dll` acts as Steam emulator loader
- **Fix:** `WINEDLLOVERRIDES=version=n,b` to use native version.dll
- **Working Config:** System Wine 11.3 Staging + version.dll override

#### Steam Emulator DLL Override Patterns
| Emulator | Key DLL | Override Needed |
|----------|---------|-----------------|
| TENOKE | version.dll | `version=n,b` |
| Goldberg | steam_api64.dll | `steam_api64=n,b` |
| CODEX | steamclient64.dll | `steamclient64=n,b` |

### Useful Commands

```bash
# Find game process after launch
ps aux | grep -iE "game|Unity|GameAssembly" | grep -v grep

# Check for crash dumps
find ~ -name "*.dmp" -mmin -10 2>/dev/null

# Find Unity player logs
find ~ -name "Player.log" -mmin -10 2>/dev/null

# Check Wine prefix version
cat /path/to/prefix/system.reg | grep -i version

# Kill all Wine processes
pkill -9 -f wine; pkill -9 -f wineserver; pkill -9 -f proton

# Install gaming dependencies (CachyOS/Arch)
sudo pacman -S cachyos-gaming-meta wine-staging giflib lib32-giflib \
    libpng lib32-libpng gnutls lib32-gnutls libxcomposite \
    lib32-libxcomposite libxinerama lib32-libxinerama openal \
    lib32-openal libpulse lib32-libpulse vkd3d lib32-vkd3d
```

### Heroic JSON Configuration

Game-specific settings file location:
```
~/.config/heroic/GamesConfig/<game-uuid>.json
```

Working template for Wine + DLL overrides:
```json
{
  "<game-uuid>": {
    "autoInstallDxvk": true,
    "autoInstallDxvkNvapi": true,
    "autoInstallVkd3d": true,
    "preferSystemLibs": false,
    "enableEsync": true,
    "enableMsync": false,
    "enableFsync": true,
    "enableWineWayland": false,
    "enviromentOptions": [
      {
        "key": "WINEDLLOVERRIDES",
        "value": "version=n,b"
      }
    ],
    "wrapperOptions": [],
    "useGameMode": true,
    "wineVersion": {
      "bin": "/usr/bin/wine",
      "name": "wine-11.3 (Staging)",
      "type": "wine",
      "wineserver": "/usr/bin/wineserver"
    },
    "winePrefix": "~/Games/Heroic/Prefixes/GameName"
  },
  "version": "v0",
  "explicit": true
}
```

---

## Related Resources

- [ProtonDB](https://www.protondb.com/) - Game compatibility database
- [WineHQ AppDB](https://appdb.winehq.org/) - Wine compatibility database
- [Goldberg Emulator](https://gitlab.com/Mr_Goldberg/goldberg_emulator) - Steam emulator for Linux
- [UMU Launcher](https://github.com/Open-Wine-Components/umu-launcher) - Universal Proton launcher
- [Heroic Games Launcher](https://heroicgameslauncher.com/) - Epic/GOG/Amazon game launcher
