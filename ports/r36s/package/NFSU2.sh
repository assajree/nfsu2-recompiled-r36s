#!/bin/bash
# PortMaster Launch Script for Need for Speed: Underground 2 (Recompiled)
# Target Devices: R36S, RG351MP, RGB20S, RK2020 (Rockchip RK3326 ARM64)
# Supported OS: ArkOS, AmberELEC, ROCKNIX, TheRA

XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}

if [ -d "/opt/system/Tools/PortMaster/" ]; then
  controlfolder="/opt/system/Tools/PortMaster"
elif [ -d "/opt/tools/PortMaster/" ]; then
  controlfolder="/opt/tools/PortMaster"
elif [ -d "$XDG_DATA_HOME/PortMaster/" ]; then
  controlfolder="$XDG_DATA_HOME/PortMaster"
else
  controlfolder="/roms/ports/PortMaster"
fi

# PortMaster is optional: a fresh dArkOS has it only after Tools > Install.PortMaster. Without it the
# game still starts (the binary reads the pad through SDL itself; nothing here needs gptokeyb).
if [ -f "$controlfolder/control.txt" ]; then
  source "$controlfolder/control.txt"
  [ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"
  get_controls
fi
ESUDO="${ESUDO:-sudo}"

CURR_TTY="/dev/tty1"
exec < "$CURR_TTY"

SCRIPT_DIR="$(dirname "$(readlink -f "$0")")"
if [ -n "$directory" ] && [ -d "/$directory/ports/nfsu2" ]; then
  GAMEDIR="/$directory/ports/nfsu2"
else
  GAMEDIR="$SCRIPT_DIR/nfsu2"
fi
cd "$GAMEDIR"

# Binary update delivered in parts (the build host can only write files of up to 30 MB to the card): join
# nfsu2.aarch64.partNN, check the result against nfsu2.aarch64.update.sha1, then replace the binary. On a
# checksum failure the parts are kept and the old binary runs. The result goes to update.log.
if [ -f nfsu2.aarch64.update.sha1 ] && ls nfsu2.aarch64.part* >/dev/null 2>&1; then
  cat nfsu2.aarch64.part* > nfsu2.aarch64.new
  if [ "$(sha1sum nfsu2.aarch64.new | cut -d' ' -f1)" = "$(tr -d ' \n\r' < nfsu2.aarch64.update.sha1)" ]; then
    chmod 755 nfsu2.aarch64.new; mv -f nfsu2.aarch64.new nfsu2.aarch64
    rm -f nfsu2.aarch64.part* nfsu2.aarch64.update.sha1 ._nfsu2.aarch64.part* ._nfsu2.aarch64.update.sha1
    echo "updated nfsu2.aarch64 ($(date)): $(sha1sum nfsu2.aarch64)" > update.log
  else
    rm -f nfsu2.aarch64.new
    echo "update parts failed the checksum ($(date)); kept the old binary" > update.log
  fi
  sync
fi

export DEVICE_ARCH="aarch64"
export LD_LIBRARY_PATH="$GAMEDIR/libs:$LD_LIBRARY_PATH"
[ -n "$sdl_controllerconfig" ] && export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"

# R36S Mali-G31 ArkOS driver bindings
export SDL_VIDEODRIVER=kmsdrm
export SDL_AUDIODRIVER=alsa
export ALSOFT_DRIVERS=alsa
export SDL_VIDEO_GL_DRIVER=libGLESv2.so
export SDL_VIDEO_EGL_DRIVER=libEGL.so
export MESA_GL_VERSION_OVERRIDE=2.1
export MESA_GLES_VERSION_OVERRIDE=2.0
export MALLOC_CHECK_=0

# Clocks: CPU, GPU (Mali) and memory controller (DMC) at their top step while the game runs. The RK3326
# devfreq governors otherwise keep the GPU and DRAM clocks low, and this game is bound by CPU and memory.
# The previous governors are restored on exit.
SUDO="${ESUDO:-sudo}"
CLOCK_STATE=""
for gov in /sys/devices/system/cpu/cpufreq/policy*/scaling_governor /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor \
           /sys/class/devfreq/*/governor; do
  [ -f "$gov" ] || continue
  old=$(cat "$gov" 2>/dev/null)
  echo performance | $SUDO tee "$gov" > /dev/null 2>&1 && CLOCK_STATE="$CLOCK_STATE $gov=$old"
done
restore_clocks() {
  for entry in $CLOCK_STATE; do
    echo "${entry#*=}" | $SUDO tee "${entry%%=*}" > /dev/null 2>&1 || true
  done
}
trap restore_clocks EXIT

# R36S 1GB RAM Protection:
# Free reclaimable page caches to maximize contiguous memory before launching
sync
echo 3 | sudo tee /proc/sys/vm/drop_caches > /dev/null 2>&1 || true

# Ensure safety swapfile to prevent OOM Killer from terminating the game during high texture loads
SWAP_TOTAL=$(free -m | awk '/Swap:/ {print $2}')
if [ -z "$SWAP_TOTAL" ] || [ "$SWAP_TOTAL" -lt 256 ]; then
  echo "[PortMaster] Ensuring 512MB safety swap on SD card..."
  if [ ! -f "$GAMEDIR/.swapfile" ]; then
    dd if=/dev/zero of="$GAMEDIR/.swapfile" bs=1M count=512 status=none
    mkswap "$GAMEDIR/.swapfile" >/dev/null 2>&1
  fi
  sudo swapon "$GAMEDIR/.swapfile" >/dev/null 2>&1 && SWAP_ADDED=1
fi

# Verify game assets presence
EXE=""
for cand in "$GAMEDIR/gamedata/SPEED2.EXE" "$GAMEDIR/gamedata/speed2.exe" "$GAMEDIR/SPEED2.EXE" "$GAMEDIR/speed2.exe"; do
  if [ -f "$cand" ]; then EXE="$cand"; break; fi
done

if [ -z "$EXE" ]; then
  printf "\033c" > "$CURR_TTY"
  printf "======================================================================\n" > "$CURR_TTY"
  printf " ERROR: Game assets not found!\n" > "$CURR_TTY"
  printf " Please copy your PC Need for Speed Underground 2 files into:\n" > "$CURR_TTY"
  printf "   %s/gamedata/\n" "$GAMEDIR" > "$CURR_TTY"
  printf " Required files: SPEED2.EXE, GLOBAL/, CARS/, TRACKS/, SOUND/, etc.\n" > "$CURR_TTY"
  printf "======================================================================\n" > "$CURR_TTY"
  sleep 5
  exit 1
fi

# Verify the executable: the binary is built from one SPEED2.EXE (config/exe_variants.txt in the source) and
# carries "NFSU2_EXE_BUILT_FOR=<id>:<size>". v10 (v1.0) is 4,788,224 bytes, v12 (European retail v1.2, No-CD) 4,800,512.
EXESIZE=$(stat -c%s "$EXE" 2>/dev/null || wc -c < "$EXE" | tr -d ' ')
# The release ships one binary per supported exe (nfsu2.aarch64.v10, nfsu2.aarch64.v12): take the one for
# this SPEED2.EXE. Otherwise a binary built yourself (build.py), plain nfsu2.aarch64, is used.
BIN=""
case "$EXESIZE" in
  4788224) [ -f "$GAMEDIR/nfsu2.aarch64.v10" ] && BIN="nfsu2.aarch64.v10" ;;
  4800512) [ -f "$GAMEDIR/nfsu2.aarch64.v12" ] && BIN="nfsu2.aarch64.v12" ;;
esac
[ -n "$BIN" ] || BIN="nfsu2.aarch64"
chmod 755 "$GAMEDIR/$BIN" 2>/dev/null || true
BUILT=$(grep -a -o -m1 'NFSU2_EXE_BUILT_FOR=[a-z0-9]*:[0-9]*' "$GAMEDIR/$BIN" 2>/dev/null | head -n1 | cut -d= -f2)
WANT_ID="${BUILT%%:*}"; WANT_SIZE="${BUILT##*:}"
if [ -z "$BUILT" ]; then
  WANT_ID="v10"; WANT_SIZE="4788224"   # binaries from before the marker were all lifted from v10
fi
[ "$WANT_ID" = "v12" ] && export NFSU2_PARALLEL_THREADS="${NFSU2_PARALLEL_THREADS:-7263c7}"
echo "[NFSU2] SPEED2.EXE: $EXESIZE bytes; $BIN was built for $WANT_ID ($WANT_SIZE bytes)" >> "$GAMEDIR/log.txt" 2>&1
if [ "$EXESIZE" != "$WANT_SIZE" ]; then
  printf "\033c" > "$CURR_TTY" 2>/dev/null || true
  printf "======================================================================\n" > "$CURR_TTY" 2>/dev/null || true
  printf " ERROR: SPEED2.EXE does not match this build.\n" > "$CURR_TTY" 2>/dev/null || true
  printf " Yours is %s bytes; %s was built from the %s exe\n" "$EXESIZE" "$BIN" "$WANT_ID" > "$CURR_TTY" 2>/dev/null || true
  printf " (%s bytes). Use that SPEED2.EXE, or build the port from yours\n" "$WANT_SIZE" > "$CURR_TTY" 2>/dev/null || true
  printf " (the 4,788,224-byte v1.0 and 4,800,512-byte v1.2 No-CD exes are supported).\n" > "$CURR_TTY" 2>/dev/null || true
  printf "======================================================================\n" > "$CURR_TTY" 2>/dev/null || true
  sleep 6
  exit 1
fi

# Unbind vtconsole to allow KMSDRM full access to DRM primary plane
printf "\033c" > "$CURR_TTY" 2>/dev/null || true
printf "\e[?25l" > "$CURR_TTY" 2>/dev/null || true
echo 0 | sudo tee /sys/class/vtconsole/vtcon0/bind > /dev/null 2>&1 || true
echo 0 | sudo tee /sys/class/vtconsole/vtcon1/bind > /dev/null 2>&1 || true

# ---------------------------------------------------------------------------
# Graphics profile and frame-rate cap.
# These feed the game's OWN PC graphics options (the registry values its Options
# menu writes), so the game renders exactly as it would on PC with those settings.
# Override in "$GAMEDIR/nfsu2.cfg", e.g.:
#   NFSU2_GRAPHICS=quality      # potato_1..3 | performance | balanced | quality
#   NFSU2_POTATO=0..3           # 0 off, 1 lowest LOD, 2 PS1 Nearest 32px, 3 Witcher Clay 8px
#   NFSU2_DRAW_BUDGET=0         # target max items/frame (0 = off/fixed dist, e.g. 260..420)
#   NFSU2_FPS=30                # 30 or 60
#   NFSU2_REGISTRY_EXTRA="g_CrowdEnable=0"   # any extra g_* option
#   NFSU2_GPU_EXTRAS=1          # test: options that cost GPU time but no CPU time (trilinear texture
#                               # filtering, colour tinting, detailed car models) on top of the profile
#   NFSU2_GPU_EXTRAS=ab         # alternate off/on at every launch (to compare two sessions' logs)
#   NFSU2_DRAW_DIST=200         # metres; scenery wholly beyond it is not drawn and the fog reaches
#                               # opaque at that distance, so nothing visibly pops (0 = the game's own)
#   NFSU2_HALF_REFLECT=2        # car envmap update divider while driving: 0 off (default), 2 = 1/2 rate, N = 1/N
#   NFSU2_CROWD=0               # override g_CrowdEnable (0 or 1; unset = use profile default)
#   NFSU2_PARTICLES=0           # override g_ParticleSystemEnable (0 or 1; unset = use profile default)
#   NFSU2_DISTANT_AI_RATE=2     # distant AI car physics/controller divider: 0 off (default), 2..4 = 1/N rate
#   NFSU2_DISTANT_AI_DIST=45    # metres from player car beyond which distant AI throttling applies
#   NFSU2_AI_CAR_DETAIL=0       # AI racer car detail reduction (0..3; player car unaffected)
#   NFSU2_TRAFFIC_DETAIL=0      # traffic car detail reduction (0..3; player car unaffected)
#   NFSU2_AI_MAX_MODELS=0       # direct AI racer part limit (0=off, 1..28; overrides DETAIL)
#   NFSU2_TRAFFIC_MAX_MODELS=0  # direct traffic car part limit (0=off, 1..6; overrides DETAIL)
# Display (the game adapts to the handheld's own screen; nothing to set on a 640x480 R36S):
#   NFSU2_ASPECT=auto           # auto: widescreen on 16:9 etc. panels, 4:3 with bars on narrower ones
#                               # 4:3: always 4:3 (black bars on the sides of a wide screen)
#   NFSU2_RENDER_SCALE=0.75     # render below the panel resolution and scale up (faster on big panels)
#   NFSU2_RENDER=854x480        # or an exact render size
#   NFSU2_SCREEN=854x480        # only if the panel size is detected wrongly
#   NFSU2_ROTATE=90             # panel mounted rotated (90 or 270; portrait panels default to 90)
#   NFSU2_SHOW_FPS=1            # frame counter on from the start (Select + R3 toggles it in game)
#   NFSU2_DEBUG_CAMERA=1        # debug free camera: L3 cycles it, the right stick turns and moves it
#   NFSU2_SKIP_INTRO=1          # fast boot: skip intro videos (EA/THX/Opening/PSA) without deleting files
#   NFSU2_ATTRACT_MODE=auto     # auto: disable 30s Title Attract Mode if FMVOpening.vp6 is missing/skipped
#                               # 0: always disable (keep Title music playing past 30s); 1: original behavior
# ---------------------------------------------------------------------------
NFSU2_GRAPHICS=balanced
NFSU2_POTATO=""
NFSU2_FPS=60
NFSU2_REGISTRY_EXTRA=""
NFSU2_GPU_EXTRAS=0
NFSU2_DRAW_DIST=""
NFSU2_DRAW_BUDGET=""
NFSU2_RENDER_SCALE=""
NFSU2_LANG=Spanish
NFSU2_HALF_REFLECT=0
NFSU2_CAR_REFLECT=""
NFSU2_HEADLIGHTS=""
NFSU2_CROWD=""
NFSU2_PARTICLES=""
NFSU2_PARTICLES_PRESET=""
NFSU2_PARTICLES_DENSITY=""
NFSU2_PARTICLES_MAX_FRAME=""
NFSU2_PARTICLES_MAX_QUADS=""
NFSU2_PARTICLES_BATCH=2
NFSU2_PARTICLES_SCALE=100
NFSU2_PARTICLES_STYLE=""
NFSU2_PARTICLES_ALPHA=""
NFSU2_PARTICLES_NEAR_CULL=""
NFSU2_PARTICLES_OPAQUE=""
NFSU2_PARTICLES_AI=on
NFSU2_PARTICLES_AI_DIST=0
NFSU2_PARTICLES_RAIN=""
NFSU2_PARTICLES_PRIORITY=""
NFSU2_PARTICLES_ALWAYSON=""
NFSU2_PARTICLES_LOG=""
NFSU2_VBO_STREAM=2
NFSU2_DISTANT_AI_RATE=""
NFSU2_DISTANT_AI_DIST=""
NFSU2_AI_CAR_DETAIL=0
NFSU2_TRAFFIC_DETAIL=0
NFSU2_AI_MAX_MODELS=0
NFSU2_TRAFFIC_MAX_MODELS=""
NFSU2_AI_LOD_PX=""
NFSU2_PLAYER_LOD_PX=0
[ -f "$GAMEDIR/nfsu2.cfg" ] && . "$GAMEDIR/nfsu2.cfg"
case "$NFSU2_GRAPHICS" in
  potato_1)
    [ -z "$NFSU2_POTATO" ] && NFSU2_POTATO=1
    [ -z "$NFSU2_DRAW_DIST" ] && NFSU2_DRAW_DIST=200
    [ -z "$NFSU2_DRAW_BUDGET" ] && NFSU2_DRAW_BUDGET=500
    [ -z "$NFSU2_AI_LOD_PX" ] && NFSU2_AI_LOD_PX=30
    [ -z "$NFSU2_TRAFFIC_MAX_MODELS" ] && NFSU2_TRAFFIC_MAX_MODELS=6
    [ -z "$NFSU2_PARTICLES_PRESET" ] && NFSU2_PARTICLES_PRESET=medium
    ;;
  potato_2)
    [ -z "$NFSU2_POTATO" ] && NFSU2_POTATO=2
    [ -z "$NFSU2_DRAW_DIST" ] && NFSU2_DRAW_DIST=200
    [ -z "$NFSU2_DRAW_BUDGET" ] && NFSU2_DRAW_BUDGET=450
    [ -z "$NFSU2_AI_LOD_PX" ] && NFSU2_AI_LOD_PX=15
    [ -z "$NFSU2_TRAFFIC_MAX_MODELS" ] && NFSU2_TRAFFIC_MAX_MODELS=6
    [ -z "$NFSU2_PARTICLES_PRESET" ] && NFSU2_PARTICLES_PRESET=low
    ;;
  potato_3)
    [ -z "$NFSU2_POTATO" ] && NFSU2_POTATO=3
    [ -z "$NFSU2_DRAW_DIST" ] && NFSU2_DRAW_DIST=200
    [ -z "$NFSU2_DRAW_BUDGET" ] && NFSU2_DRAW_BUDGET=400
    [ -z "$NFSU2_AI_LOD_PX" ] && NFSU2_AI_LOD_PX=15
    [ -z "$NFSU2_TRAFFIC_MAX_MODELS" ] && NFSU2_TRAFFIC_MAX_MODELS=6
    [ -z "$NFSU2_PARTICLES_PRESET" ] && NFSU2_PARTICLES_PRESET=off
    ;;
  anime)
    [ -z "$NFSU2_POTATO" ] && NFSU2_POTATO=3
    [ -z "${NFSU2_POTATO_NEAR_DIST:-}" ] && NFSU2_POTATO_NEAR_DIST=0
    [ -z "${NFSU2_TOON:-}" ] && NFSU2_TOON=3
    [ -z "${NFSU2_TOON_STYLE:-}" ] && NFSU2_TOON_STYLE=modellista
    [ -z "${NFSU2_OUTLINE:-}" ] && NFSU2_OUTLINE=2
    [ -z "${NFSU2_OUTLINE_WIDTH:-}" ] && NFSU2_OUTLINE_WIDTH=3
    [ -z "$NFSU2_DRAW_DIST" ] && NFSU2_DRAW_DIST=120
    [ -z "$NFSU2_DRAW_BUDGET" ] && NFSU2_DRAW_BUDGET=0
    [ -z "${NFSU2_VBO_STREAM:-}" ] && NFSU2_VBO_STREAM=2
    [ -z "${NFSU2_AI_SHADOW:-}" ] && NFSU2_AI_SHADOW=0
    [ -z "${NFSU2_AI_REFLECT:-}" ] && NFSU2_AI_REFLECT=0
    [ -z "${NFSU2_AI_HI_LOD_COUNT:-}" ] && NFSU2_AI_HI_LOD_COUNT=2
    [ -z "${NFSU2_AI_HI_LOD_DIST:-}" ] && NFSU2_AI_HI_LOD_DIST=15
    [ -z "${NFSU2_AI_FAR_LOD_PX:-}" ] && NFSU2_AI_FAR_LOD_PX=15
    [ -z "${NFSU2_AI_BEHIND_PENALTY:-}" ] && NFSU2_AI_BEHIND_PENALTY=6
    [ -z "$NFSU2_TRAFFIC_MAX_MODELS" ] && NFSU2_TRAFFIC_MAX_MODELS=6
    [ -z "$NFSU2_TRAFFIC_DETAIL" ] && NFSU2_TRAFFIC_DETAIL=0
    [ -z "${NFSU2_PARTICLES:-}" ] && NFSU2_PARTICLES=1
    [ -z "$NFSU2_PARTICLES_PRESET" ] && NFSU2_PARTICLES_PRESET=custom
    [ -z "${NFSU2_PARTICLES_BATCH:-}" ] && NFSU2_PARTICLES_BATCH=2
    [ -z "$NFSU2_PARTICLES_STYLE" ] && NFSU2_PARTICLES_STYLE=custom
    [ -z "${NFSU2_PARTICLES_SCALE:-}" ] && NFSU2_PARTICLES_SCALE=185
    [ -z "${NFSU2_PARTICLES_ALPHA:-}" ] && NFSU2_PARTICLES_ALPHA=200
    [ -z "${NFSU2_PARTICLES_OPAQUE:-}" ] && NFSU2_PARTICLES_OPAQUE=30
    [ -z "${NFSU2_PARTICLES_MAX_QUADS:-}" ] && NFSU2_PARTICLES_MAX_QUADS=32
    [ -z "${NFSU2_PARTICLES_NEAR_CULL:-}" ] && NFSU2_PARTICLES_NEAR_CULL=1.0
    [ -z "${NFSU2_PARTICLES_DENSITY:-}" ] && NFSU2_PARTICLES_DENSITY=100
    [ -z "${NFSU2_PARTICLES_MAX_FRAME:-}" ] && NFSU2_PARTICLES_MAX_FRAME=32
    [ -z "${NFSU2_PARTICLES_AI:-}" ] && NFSU2_PARTICLES_AI=off
    [ -z "${NFSU2_PARTICLES_AI_DIST:-}" ] && NFSU2_PARTICLES_AI_DIST=20
    ;;
  performance)
    [ -z "$NFSU2_POTATO" ] && NFSU2_POTATO=0
    [ -z "$NFSU2_DRAW_DIST" ] && NFSU2_DRAW_DIST=200
    [ -z "$NFSU2_DRAW_BUDGET" ] && NFSU2_DRAW_BUDGET=0
    [ -z "$NFSU2_AI_LOD_PX" ] && NFSU2_AI_LOD_PX=0
    [ -z "$NFSU2_TRAFFIC_MAX_MODELS" ] && NFSU2_TRAFFIC_MAX_MODELS=0
    [ -z "$NFSU2_PARTICLES_PRESET" ] && NFSU2_PARTICLES_PRESET=medium
    ;;
  quality)
    [ -z "$NFSU2_POTATO" ] && NFSU2_POTATO=0
    [ -z "$NFSU2_DRAW_DIST" ] && NFSU2_DRAW_DIST=200
    [ -z "$NFSU2_DRAW_BUDGET" ] && NFSU2_DRAW_BUDGET=0
    [ -z "$NFSU2_AI_LOD_PX" ] && NFSU2_AI_LOD_PX=0
    [ -z "$NFSU2_TRAFFIC_MAX_MODELS" ] && NFSU2_TRAFFIC_MAX_MODELS=0
    [ -z "$NFSU2_PARTICLES_PRESET" ] && NFSU2_PARTICLES_PRESET=full
    ;;
  *)
    [ -z "$NFSU2_POTATO" ] && NFSU2_POTATO=0
    [ -z "$NFSU2_DRAW_DIST" ] && NFSU2_DRAW_DIST=200
    [ -z "$NFSU2_DRAW_BUDGET" ] && NFSU2_DRAW_BUDGET=0
    [ -z "$NFSU2_AI_LOD_PX" ] && NFSU2_AI_LOD_PX=0
    [ -z "$NFSU2_TRAFFIC_MAX_MODELS" ] && NFSU2_TRAFFIC_MAX_MODELS=0
    [ -z "$NFSU2_PARTICLES_PRESET" ] && NFSU2_PARTICLES_PRESET=high
    ;;
esac
[ -z "$NFSU2_PARTICLES_STYLE" ] && NFSU2_PARTICLES_STYLE=soft
case "$NFSU2_PARTICLES_STYLE" in
  dense)
    [ -z "$NFSU2_PARTICLES_ALPHA" ] && NFSU2_PARTICLES_ALPHA=150
    [ -z "$NFSU2_PARTICLES_NEAR_CULL" ] && NFSU2_PARTICLES_NEAR_CULL=1.5
    [ -z "$NFSU2_PARTICLES_OPAQUE" ] && NFSU2_PARTICLES_OPAQUE=0
    ;;
  opaque_ps1)
    [ -z "$NFSU2_PARTICLES_ALPHA" ] && NFSU2_PARTICLES_ALPHA=150
    [ -z "$NFSU2_PARTICLES_NEAR_CULL" ] && NFSU2_PARTICLES_NEAR_CULL=1.5
    [ -z "$NFSU2_PARTICLES_OPAQUE" ] && NFSU2_PARTICLES_OPAQUE=40
    ;;
  soft)
    [ -z "$NFSU2_PARTICLES_ALPHA" ] && NFSU2_PARTICLES_ALPHA=100
    [ -z "$NFSU2_PARTICLES_NEAR_CULL" ] && NFSU2_PARTICLES_NEAR_CULL=0
    [ -z "$NFSU2_PARTICLES_OPAQUE" ] && NFSU2_PARTICLES_OPAQUE=0
    ;;
esac
[ -z "$NFSU2_PARTICLES_ALPHA" ] && NFSU2_PARTICLES_ALPHA=100
[ -z "$NFSU2_PARTICLES_NEAR_CULL" ] && NFSU2_PARTICLES_NEAR_CULL=0
[ -z "$NFSU2_PARTICLES_OPAQUE" ] && NFSU2_PARTICLES_OPAQUE=0
[ -z "$NFSU2_DISTANT_AI_RATE" ] && NFSU2_DISTANT_AI_RATE=0
[ -z "$NFSU2_DISTANT_AI_DIST" ] && NFSU2_DISTANT_AI_DIST=45
[ -z "$NFSU2_AI_CAR_DETAIL" ] && NFSU2_AI_CAR_DETAIL=0
[ -z "$NFSU2_TRAFFIC_DETAIL" ] && NFSU2_TRAFFIC_DETAIL=0
[ -z "$NFSU2_AI_MAX_MODELS" ] && NFSU2_AI_MAX_MODELS=0
[ -z "$NFSU2_TRAFFIC_MAX_MODELS" ] && NFSU2_TRAFFIC_MAX_MODELS=0
export NFSU2_POTATO NFSU2_DRAW_DIST NFSU2_DRAW_BUDGET NFSU2_LANG NFSU2_HALF_REFLECT NFSU2_DISTANT_AI_RATE NFSU2_DISTANT_AI_DIST NFSU2_AI_CAR_DETAIL NFSU2_TRAFFIC_DETAIL NFSU2_AI_MAX_MODELS NFSU2_TRAFFIC_MAX_MODELS NFSU2_AI_LOD_PX NFSU2_PLAYER_LOD_PX
for v in NFSU2_ASPECT NFSU2_RENDER_SCALE NFSU2_RENDER NFSU2_SCREEN NFSU2_ROTATE NFSU2_SHOW_FPS NFSU2_CROWD NFSU2_PARTICLES NFSU2_PARTICLES_PRESET NFSU2_PARTICLES_DENSITY NFSU2_PARTICLES_MAX_FRAME NFSU2_PARTICLES_MAX_QUADS NFSU2_PARTICLES_BATCH NFSU2_PARTICLES_SCALE NFSU2_PARTICLES_STYLE NFSU2_PARTICLES_ALPHA NFSU2_PARTICLES_NEAR_CULL NFSU2_PARTICLES_OPAQUE NFSU2_PARTICLES_AI NFSU2_PARTICLES_AI_DIST NFSU2_PARTICLES_RAIN NFSU2_FORCE_RAIN NFSU2_RAIN_DENSITY NFSU2_STRETCH_RECT NFSU2_STRETCH_RATE NFSU2_ASYNC_STRETCH NFSU2_PARTICLES_PRIORITY NFSU2_PARTICLES_ALWAYSON NFSU2_PARTICLES_LOG NFSU2_AI_HI_LOD_COUNT NFSU2_AI_HI_LOD_DIST NFSU2_AI_BEHIND_PENALTY NFSU2_AI_FAR_LOD_PX NFSU2_AI_SHADOW NFSU2_AI_REFLECT NFSU2_VBO_STREAM NFSU2_SUBTITLES NFSU2_SKIP_INTRO NFSU2_ATTRACT_MODE NFSU2_DEBUG_CAMERA NFSU2_TOON NFSU2_TOON_STYLE NFSU2_TOON_WORLD NFSU2_OUTLINE NFSU2_OUTLINE_WIDTH NFSU2_POTATO_NEAR_DIST; do
  eval "[ -n \"\${$v:-}\" ] && export $v"
done
# HUD layout table of ThirteenAG's widescreen fix (MIT, see widescreen/LICENSE), used on wide screens
# unless the game folder has its own scripts/NFSUnderground2.WidescreenFix.dat.
export NFSU2_WIDESCREEN_DAT="$GAMEDIR/widescreen/NFSUnderground2.WidescreenFix.dat"

# Per-preset rain defaults when unset in nfsu2.cfg
case "$NFSU2_GRAPHICS" in
  potato_2|potato_3|anime)
    [ -z "${NFSU2_RAIN_DENSITY:-}" ] && NFSU2_RAIN_DENSITY=0
    [ -z "${NFSU2_STRETCH_RATE:-}" ] && NFSU2_STRETCH_RATE=4
    ;;
  potato_1|performance)
    [ -z "${NFSU2_RAIN_DENSITY:-}" ] && NFSU2_RAIN_DENSITY=30
    [ -z "${NFSU2_STRETCH_RATE:-}" ] && NFSU2_STRETCH_RATE=4
    ;;
  quality)
    [ -z "${NFSU2_RAIN_DENSITY:-}" ] && NFSU2_RAIN_DENSITY=100
    [ -z "${NFSU2_STRETCH_RATE:-}" ] && NFSU2_STRETCH_RATE=4
    ;;
  *)
    [ -z "${NFSU2_RAIN_DENSITY:-}" ] && NFSU2_RAIN_DENSITY=50
    [ -z "${NFSU2_STRETCH_RATE:-}" ] && NFSU2_STRETCH_RATE=4
    ;;
esac
export NFSU2_RAIN_DENSITY NFSU2_STRETCH_RATE
COMMON="NotFirstTime=1;g_MotionBlurEnable=0;g_LightStreaksEnable=0;g_DepthOfFieldEnable=0;g_OverBrightEnable=0;g_BleachByPassEnable=0;g_FSAALevel=0;g_RacingResolution=0;g_VSyncOn=0;g_CarDamageEnable=0"
case "$NFSU2_GRAPHICS" in
  potato_1)
    PROFILE="g_PerformanceLevel=0;g_TextureFiltering=0;g_CarEnvironmentMapEnable=0;g_CarEnvironmentMapUpdateData=0;g_CarShadowEnable=0;g_CarHeadlightEnable=1;g_CarLightingEnable=0;g_CrowdEnable=0;g_RoadReflectionEnable=1;g_RainEnable=1;g_FogEnable=1;g_HorizonFogEnable=1;g_LightGlowEnable=0;g_AnimatedTextureEnable=0;g_ParticleSystemEnable=0;g_WorldLodLevel=0;g_CarLodLevel=0;g_TintingEnable=0" ;;
  potato_2|potato_3)
    PROFILE="g_PerformanceLevel=0;g_TextureFiltering=0;g_CarEnvironmentMapEnable=0;g_CarEnvironmentMapUpdateData=0;g_CarShadowEnable=0;g_CarHeadlightEnable=0;g_CarLightingEnable=0;g_CrowdEnable=0;g_RoadReflectionEnable=0;g_RainEnable=0;g_FogEnable=1;g_HorizonFogEnable=1;g_LightGlowEnable=0;g_AnimatedTextureEnable=0;g_ParticleSystemEnable=0;g_WorldLodLevel=0;g_CarLodLevel=0;g_TintingEnable=0" ;;
  anime)
    PROFILE="g_PerformanceLevel=1;g_TextureFiltering=0;g_CarEnvironmentMapEnable=0;g_CarEnvironmentMapUpdateData=0;g_CarShadowEnable=0;g_CarHeadlightEnable=0;g_CarLightingEnable=0;g_CrowdEnable=0;g_RoadReflectionEnable=0;g_RainEnable=1;g_FogEnable=1;g_HorizonFogEnable=1;g_LightGlowEnable=1;g_AnimatedTextureEnable=0;g_ParticleSystemEnable=1;g_WorldLodLevel=0;g_CarLodLevel=0;g_TintingEnable=0" ;;
  performance)
    PROFILE="g_PerformanceLevel=1;g_TextureFiltering=1;g_CarEnvironmentMapEnable=0;g_CarEnvironmentMapUpdateData=0;g_CarShadowEnable=1;g_CarHeadlightEnable=1;g_CarLightingEnable=1;g_CrowdEnable=0;g_RoadReflectionEnable=0;g_RainEnable=1;g_FogEnable=1;g_HorizonFogEnable=1;g_LightGlowEnable=0;g_AnimatedTextureEnable=1;g_ParticleSystemEnable=0;g_WorldLodLevel=0;g_CarLodLevel=0;g_TintingEnable=0" ;;
  quality)
    PROFILE="g_PerformanceLevel=3;g_TextureFiltering=2;g_CarEnvironmentMapEnable=1;g_CarEnvironmentMapUpdateData=1;g_CarShadowEnable=1;g_CarHeadlightEnable=1;g_CarLightingEnable=1;g_CrowdEnable=1;g_RoadReflectionEnable=1;g_RainEnable=1;g_FogEnable=1;g_HorizonFogEnable=1;g_LightGlowEnable=1;g_AnimatedTextureEnable=1;g_ParticleSystemEnable=1;g_WorldLodLevel=3;g_CarLodLevel=1;g_TintingEnable=1" ;;
  *)
    PROFILE="g_PerformanceLevel=2;g_TextureFiltering=1;g_CarEnvironmentMapEnable=1;g_CarEnvironmentMapUpdateData=0;g_CarShadowEnable=1;g_CarHeadlightEnable=1;g_CarLightingEnable=1;g_CrowdEnable=0;g_RoadReflectionEnable=0;g_RainEnable=1;g_FogEnable=1;g_HorizonFogEnable=1;g_LightGlowEnable=1;g_AnimatedTextureEnable=1;g_ParticleSystemEnable=1;g_WorldLodLevel=1;g_CarLodLevel=0;g_TintingEnable=0" ;;
esac
if [ "$NFSU2_GPU_EXTRAS" = "ab" ]; then
  if [ -f "$GAMEDIR/.gpu_extras_on" ]; then NFSU2_GPU_EXTRAS=0; rm -f "$GAMEDIR/.gpu_extras_on"
  else NFSU2_GPU_EXTRAS=1; touch "$GAMEDIR/.gpu_extras_on"; fi
fi
GPU_EXTRAS=""
[ "$NFSU2_GPU_EXTRAS" = "1" ] && GPU_EXTRAS="g_TextureFiltering=2;g_TintingEnable=1;g_CarLodLevel=1"
TRADE_OFFS=""
if [ "${NFSU2_CAR_REFLECT:-}" = "0" ]; then
  TRADE_OFFS="${TRADE_OFFS:+${TRADE_OFFS};}g_CarEnvironmentMapEnable=0;g_CarEnvironmentMapUpdateData=0"
elif [ "${NFSU2_CAR_REFLECT:-}" = "1" ]; then
  TRADE_OFFS="${TRADE_OFFS:+${TRADE_OFFS};}g_CarEnvironmentMapEnable=1;g_CarEnvironmentMapUpdateData=1"
fi
[ -n "${NFSU2_HEADLIGHTS:-}" ] && TRADE_OFFS="${TRADE_OFFS:+${TRADE_OFFS};}g_CarHeadlightEnable=$NFSU2_HEADLIGHTS"
[ -n "${NFSU2_CROWD:-}" ] && TRADE_OFFS="${TRADE_OFFS:+${TRADE_OFFS};}g_CrowdEnable=$NFSU2_CROWD"
[ -n "${NFSU2_PARTICLES:-}" ] && TRADE_OFFS="${TRADE_OFFS:+${TRADE_OFFS};}g_ParticleSystemEnable=$NFSU2_PARTICLES"
export NFSU2_REGISTRY="$COMMON;$PROFILE${GPU_EXTRAS:+;$GPU_EXTRAS}${TRADE_OFFS:+;$TRADE_OFFS}${NFSU2_REGISTRY_EXTRA:+;$NFSU2_REGISTRY_EXTRA}"
CAP_ARG="--cap=${NFSU2_FPS:-30}"

# Record the clocks actually in effect (launcher.log next to log.txt)
{
  echo "[launcher] graphics=$NFSU2_GRAPHICS gpu_extras=$NFSU2_GPU_EXTRAS fps=$NFSU2_FPS"
  # What this kernel offers for GPU load (read by the binary for its [NFSU2 GPU] log line)
  for d in /sys/class/devfreq/*; do [ -d "$d" ] && echo "[launcher] devfreq $d: $(ls "$d" 2>/dev/null | tr '\n' ' ')"; done
  for f in /sys/devices/platform/*gpu*/utilisation /sys/class/misc/mali0/device/utilisation; do
    [ -f "$f" ] && echo "[launcher] $f = $(cat "$f" 2>/dev/null)"
  done
  ls -d /sys/devices/platform/*gpu* 2>/dev/null | sed 's/^/[launcher] gpu device /'
  for f in /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq /sys/class/devfreq/*/cur_freq; do
    [ -f "$f" ] && echo "[launcher] $f = $(cat "$f" 2>/dev/null) ($(cat "$(dirname "$f")/governor" 2>/dev/null || cat "$(dirname "$f")/scaling_governor" 2>/dev/null))"
  done
  free -m
  uname -a
  for f in /sys/kernel/mm/transparent_hugepage/enabled /sys/kernel/mm/transparent_hugepage/defrag /sys/kernel/mm/transparent_hugepage/hpage_pmd_size; do
    [ -f "$f" ] && echo "[launcher] $f = $(cat "$f" 2>/dev/null)"
  done
  grep -i huge /proc/meminfo
} > "$GAMEDIR/launcher.log" 2>&1

# Keep the previous run's log (a crash on one run is otherwise overwritten by the next launch)
[ -f "$GAMEDIR/log.txt" ] && mv -f "$GAMEDIR/log.txt" "$GAMEDIR/log.prev.txt"

# GPTOKEYB: START + SELECT exit shortcut.
if [ -n "${GPTOKEYB:-}" ]; then
  $GPTOKEYB "$BIN" -k &
fi

# Launch game: GLES 2.0 at the screen's native resolution (see Display above)
LANG_ARG="--lang=$NFSU2_LANG"
echo "[NFSU2] running $BIN" > "$GAMEDIR/log.txt"
"./$BIN" "$GAMEDIR/gamedata" $CAP_ARG $LANG_ARG >> "$GAMEDIR/log.txt" 2>&1
EXIT_CODE=$?

# Get everything onto the card before the console returns to the menu (people often switch off right
# after quitting): pending writes first, then the swap file this launcher enabled on the card.
sync
if [ -n "$SWAP_ADDED" ]; then
  sudo swapoff "$GAMEDIR/.swapfile" >/dev/null 2>&1
  sync
fi

# Restore console and services on exit
echo 1 | sudo tee /sys/class/vtconsole/vtcon0/bind > /dev/null 2>&1 || true
echo 1 | sudo tee /sys/class/vtconsole/vtcon1/bind > /dev/null 2>&1 || true
$ESUDO systemctl restart oga_events >/dev/null 2>&1 &
printf "\033c" > "$CURR_TTY" 2>/dev/null || true
printf "\e[?25h" > "$CURR_TTY" 2>/dev/null || true
exit $EXIT_CODE
