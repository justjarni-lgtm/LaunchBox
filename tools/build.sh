#!/usr/bin/env bash
# ps5-native-app-boilerplate - Native Linux/WSL application build.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Compiles, links, signs, validates, and assembles the root skeleton app.

set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
# The app folder is the only output. "Folder" is still accepted from older callers.
[[ $# -eq 0 || ($# -eq 1 && ${1,,} == folder) ]] || {
    echo "usage: tools/build.sh [Folder]" >&2
    exit 2
}
# What a build that is not a release calls itself, such as a pull request's number and
# commit. Checked before anything is built; written into the app folder further down.
if [[ -n ${BUILD_LABEL:-} ]]; then
    [[ $BUILD_LABEL =~ ^[A-Za-z0-9\ ,._#-]{1,40}$ ]] || {
        echo "BUILD_LABEL must be 1 to 40 letters, digits, spaces or , . _ # -" >&2
        exit 2
    }
fi

for command in python3 sha256sum; do
    command -v "$command" >/dev/null || {
        echo "missing required command: $command" >&2
        exit 2
    }
done
bash "$root/tools/setup-native-dependencies.sh" >/dev/null

param="$root/sce_sys/param.json"
title_id=$(python3 - "$param" <<'PY'
import json, re, sys

with open(sys.argv[1], encoding="utf-8") as source:
    value = json.load(source)

title_id = value.get("titleId", "")
concept_id = value.get("conceptId", "")
content_id = value.get("contentId", "")
if not re.fullmatch(r"PPSA\d{5}", title_id):
    raise SystemExit("param.json titleId must use PPSA followed by five digits")
if not re.fullmatch(r"\d{5}", concept_id):
    raise SystemExit("param.json conceptId must contain five digits")
if (not re.fullmatch(r"[A-Z]{2}\d{4}-PPSA\d{5}_00-[A-Z0-9]{16}", content_id)
        or title_id not in content_id):
    raise SystemExit("param.json contentId must be valid and contain titleId")
if not re.fullmatch(r"\d{2}\.\d{3}\.\d{3}", value.get("contentVersion", "")):
    raise SystemExit("param.json contentVersion must use NN.NNN.NNN")
if not re.fullmatch(r"\d{2}\.\d{2}", value.get("masterVersion", "")):
    raise SystemExit("param.json masterVersion must use NN.NN")
size = value.get("downloadDataSize")
if isinstance(size, bool) or not isinstance(size, int) or size < 0:
    raise SystemExit("param.json downloadDataSize must be a non-negative integer")

category = value.get("applicationCategoryType")
badge = value.get("contentBadgeType")
if (category, badge) not in {(0, 1), (65536, 2)}:
    raise SystemExit("param.json category and badge must describe a game or media app")
if category == 0:
    intents = value.get("gameIntent", {}).get("permittedIntents", [])
    if not any(item.get("intentType") == "launchActivity" for item in intents):
        raise SystemExit("game param.json must permit the launchActivity intent")
elif "gameIntent" in value:
    raise SystemExit("media param.json must not contain gameIntent")

localized = value.get("localizedParameters", {})
language = localized.get("defaultLanguage", "")
title = localized.get(language, {}).get("titleName", "")
if not isinstance(title, str) or not title.strip():
    raise SystemExit("param.json default-language titleName cannot be empty")
print(title_id)
PY
)

# Loader/container constants validated on firmware 6.02 and 12.70. These are
# deliberately separate from the public application version in param.json.
module_sdk=0x02000009
companion_sdk=0x08050001
fself_magic=0x1D3D154F

bash "$root/tools/validate-assets.sh" "$root/sce_sys"

sdk_root="$root/.deps/native/ps5-payload-sdk"

build="$root/build"
dist="$root/dist"
native="$root/tooling/native"
tool="$build/host/ps5-native-tool"
mkdir -p "$build/host" "$build/obj" "$dist"
bash "$root/tools/build-host-tools.sh"
source "$root/tools/ninja-build.sh"
ninja_begin "$build/app.ninja"
target_compiler=$(command -v "${PS5_CLANG:-clang-18}")

mapfile -d '' -t source_paths < <(
    find "$root/src" -type f \( -name '*.c' -o -name '*.cc' -o -name '*.cpp' \) \
        -print0 | sort -z
)
sources=()
for source in "${source_paths[@]}"; do
    sources+=("${source#"$root/"}")
done
(( ${#sources[@]} > 0 )) || { echo "src/ has no C or C++ sources" >&2; exit 2; }

definitions=()
includes=()
archives=()
import_stubs=()
pacbrew_packages=()
pacbrew_includes=()
pacbrew_archives=()
[[ -z ${APP_DEFINITIONS:-} ]] || read -r -a definitions <<< "$APP_DEFINITIONS"
[[ -z ${APP_INCLUDE_PATHS:-} ]] || read -r -a includes <<< "$APP_INCLUDE_PATHS"
[[ -z ${APP_STATIC_ARCHIVES:-} ]] || read -r -a archives <<< "$APP_STATIC_ARCHIVES"
[[ -z ${APP_IMPORT_STUBS:-} ]] || read -r -a import_stubs <<< "$APP_IMPORT_STUBS"
[[ -z ${PACBREW_PACKAGES:-} ]] || read -r -a pacbrew_packages <<< "$PACBREW_PACKAGES"
[[ -z ${PACBREW_INCLUDE_PATHS:-} ]] || read -r -a pacbrew_includes <<< "$PACBREW_INCLUDE_PATHS"
[[ -z ${PACBREW_STATIC_ARCHIVES:-} ]] || read -r -a pacbrew_archives <<< "$PACBREW_STATIC_ARCHIVES"
# A prepared workspace already has the target CHD reader. Use it even when
# the build runs without an explicit override, such as a resumed Cloud build.
chd_prefix=${LIMITLESS_CHD_PREFIX-}
if [[ ! ${LIMITLESS_CHD_PREFIX+x} && -f $root/.deps/native/limitless-chd/lib/libchdr.a ]]; then
    chd_prefix=.deps/native/limitless-chd
fi
if [[ -n $chd_prefix ]]; then
    includes+=("$chd_prefix/include")
    archives+=("$chd_prefix/lib/libchdr.a")
    definitions+=(HUI_PS2_CHD=1)
    pacbrew_archives+=(lib/libzstd.a lib/libz.a)
fi

pacbrew_cflags=()
pacbrew_libs=()
if (( ${#pacbrew_packages[@]} > 0 || ${#pacbrew_includes[@]} > 0 || ${#pacbrew_archives[@]} > 0 )); then
    pacbrew_resolution=$(bash "$root/tools/setup-pacbrew-dependencies.sh" \
        --resolve "${pacbrew_packages[@]}")
    mapfile -d '' -t pacbrew_cflags < <(python3 -c \
        'import json,sys; [print(v, end="\0") for v in json.loads(sys.argv[1])["cflags"]]' \
        "$pacbrew_resolution")
    # Some ports' pkg-config files put compiler flags among their libraries
    # (libwebp's -D_THREAD_SAFE), which the linker refuses: only those go.
    mapfile -d '' -t pacbrew_libs < <(python3 -c \
        'import json,sys; [print(v, end="\0") for v in json.loads(sys.argv[1])["libs"] if not v.startswith("-D")]' \
        "$pacbrew_resolution")
    pacbrew_root=$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["root"])' \
        "$pacbrew_resolution")
    for include in "${pacbrew_includes[@]}"; do
        [[ $include =~ ^[A-Za-z0-9_.+-]+(/[A-Za-z0-9_.+-]+)*$ &&
            -d $pacbrew_root/user/homebrew/$include ]] || {
            echo "invalid PacBrew include path: $include" >&2; exit 2;
        }
        pacbrew_cflags+=("-I$pacbrew_root/user/homebrew/$include")
    done
    for archive in "${pacbrew_archives[@]}"; do
        [[ $archive =~ ^[A-Za-z0-9_.+-]+(/[A-Za-z0-9_.+-]+)*\.a$ &&
            -f $pacbrew_root/user/homebrew/$archive ]] || {
            echo "invalid PacBrew static archive: $archive" >&2; exit 2;
        }
        pacbrew_libs+=("$pacbrew_root/user/homebrew/$archive")
    done
    printf 'PacBrew dependencies: %s\n' "${pacbrew_packages[*]:-(manual archives)}"
fi

if [[ " ${pacbrew_packages[*]} " == *" libavformat "* &&
      " ${pacbrew_packages[*]} " == *" libswscale "* ]]; then
    definitions+=(HUI_FFMPEG_PREVIEWS)
    if [[ " ${pacbrew_packages[*]} " == *" libswresample "* ]]; then
        definitions+=(HUI_FFMPEG_PREVIEW_AUDIO)
    fi
fi

objects=()
for source in "${sources[@]}"; do
    [[ $source =~ ^src/[A-Za-z0-9_./-]+\.(c|cc|cpp)$ && -f $root/$source ]] || {
        echo "invalid source: $source" >&2; exit 2;
    }
    object="$build/obj/$source.o"
    mkdir -p "$(dirname "$object")"
    if [[ $source == *.c ]]; then standard=-std=c11; else standard=-std=c++20; fi
    args=("$standard" -O2 -Wall -Wextra -ffunction-sections -fdata-sections)
    [[ $source == *.c ]] || args+=(-fno-exceptions -fno-rtti)
    # Vendored upstream code is built as published; its warnings are not ours to fix.
    [[ $source != src/third_party/* ]] || args+=(-w)
    for definition in "${definitions[@]}"; do
        [[ $definition =~ ^[A-Za-z_][A-Za-z0-9_]*(=[A-Za-z0-9_]+)?$ ]] || {
            echo "invalid compile definition: $definition" >&2; exit 2;
        }
        args+=("-D$definition")
    done
    for include in "${includes[@]}"; do
        [[ $include =~ ^[A-Za-z0-9_.-]+(/[A-Za-z0-9_.-]+)*$ && -d $root/$include ]] || {
            echo "invalid include path: $include" >&2; exit 2;
        }
        args+=("-I$root/$include")
    done
    args+=("${pacbrew_cflags[@]}")
    ninja_inputs=("$root/$source" "$root/tooling/prospero-clang18" "$target_compiler")
    ninja_edge CC "$object" env PS5_PAYLOAD_SDK="$sdk_root" \
        PS5_CLANG="$target_compiler" USE_CCACHE="${USE_CCACHE:-1}" \
        sh "$root/tooling/prospero-clang18" "${args[@]}" \
        -MD -MF "$object.d" -c "$root/$source" -o "$object"
    objects+=("$object")
done

for name in app_crt app_cpp_runtime; do
    object="$build/obj/$name.o"
    ninja_inputs=("$native/$name.cpp" "$root/tooling/prospero-clang18" "$target_compiler")
    ninja_edge CXX "$object" env PS5_PAYLOAD_SDK="$sdk_root" \
        PS5_CLANG="$target_compiler" USE_CCACHE="${USE_CCACHE:-1}" \
        sh "$root/tooling/prospero-clang18" \
        -std=c++20 -O2 -Wall -Wextra -fno-exceptions -fno-rtti \
        -ffunction-sections -fdata-sections -MD -MF "$object.d" \
        -c "$native/$name.cpp" -o "$object"
done

link_inputs=("$build/obj/app_crt.o" "$build/obj/app_cpp_runtime.o" "${objects[@]}")
for archive in "${archives[@]}"; do
    [[ $archive =~ ^[A-Za-z0-9_.-]+(/[A-Za-z0-9_.-]+)*\.a$ && -f $root/$archive ]] || {
        echo "invalid static archive: $archive" >&2; exit 2;
    }
    link_inputs+=("$root/$archive")
done
if (( ${#pacbrew_libs[@]} > 0 )); then
    link_inputs+=(--start-group "${pacbrew_libs[@]}" --end-group)
fi
# Extra import libraries (for example the OpenGL SDK's AGC stubs) are linked like
# SDK stubs and handed to the converter so their imports resolve to modules.
stub_paths=()
stub_options=()
for stub in "${import_stubs[@]}"; do
    [[ $stub =~ ^[A-Za-z0-9_.-]+(/[A-Za-z0-9_.-]+)*\.so$ && -f $root/$stub ]] || {
        echo "invalid import stub: $stub" >&2; exit 2;
    }
    stub_paths+=("$root/$stub")
    stub_options+=(--stub "$root/$stub")
done
# The OpenGL runtime needs the process-lifetime heap in src/runtime/app_heap.c.
wrap_options=()
# The splash picture is hidden when the app says so (src/runtime/runtime_shims.c).
if grep -qs '__wrap_sceSystemServiceHideSplashScreen' "$root/src/runtime/runtime_shims.c"; then
    wrap_options+=("--wrap=sceSystemServiceHideSplashScreen")
fi
if [[ -f $root/src/runtime/app_heap.c ]]; then
    for symbol in malloc calloc realloc free posix_memalign malloc_usable_size; do
        wrap_options+=("--wrap=$symbol")
    done
fi
ninja_inputs=("$native/ps5-pie.ld" "$native/app-symbols.map" "$sdk_root/bin/prospero-lld")
for input in "${link_inputs[@]}" "${stub_paths[@]}" "$sdk_root"/target/lib/*.so; do
    [[ $input == -* ]] || ninja_inputs+=("$input")
done
if [[ -n ${pacbrew_root:-} ]]; then
    # pkg-config can return -l flags: track the libraries those flags search.
    while IFS= read -r -d '' input; do
        ninja_inputs+=("$input")
    done < <(find "$pacbrew_root" -type f \( -name '*.a' -o -name '*.so' \) -print0 | sort -z)
fi
ninja_edge LINK "$build/llvm-pie.elf" "$sdk_root/bin/prospero-lld" \
    -T "$native/ps5-pie.ld" --eh-frame-hdr "${wrap_options[@]}" \
    --version-script "$native/app-symbols.map" \
    -e _start -o "$build/llvm-pie.elf" "${link_inputs[@]}" \
    --as-needed "${stub_paths[@]}" "$sdk_root"/target/lib/*.so
ninja_inputs=("$build/llvm-pie.elf" "$tool" "${stub_paths[@]}" "$sdk_root"/target/lib/*.so)
ninja_edge CONVERT "$build/eboot.elf" "$tool" link --in "$build/llvm-pie.elf" --out "$build/eboot.elf" \
    "${stub_options[@]}" --stub-dir "$sdk_root/target/lib" --module-sdk "$module_sdk" \
    --companion-sdk "$companion_sdk" --file-name eboot.elf
ninja_run

app="$dist/$title_id"
rm -rf -- "$app"
mkdir -p "$app/sce_sys" "$app/sce_module"
"$tool" self --sign --in "$build/eboot.elf" --out "$app/eboot.bin" \
    --magic "$fself_magic"

cp "$param" "$app/sce_sys/param.json"
# Says which build this is, for an app that reads it; a release has none.
[[ -z ${BUILD_LABEL:-} ]] || printf '%s\n' "$BUILD_LABEL" > "$app/build-label.txt"
for asset in icon0.png pic0.dds pic1.dds snd0.at9; do
    [[ -f $root/sce_sys/$asset ]] && cp "$root/sce_sys/$asset" "$app/sce_sys/$asset"
done
[[ ! -d $root/assets ]] || cp -a "$root/assets" "$app/assets"
if [[ -n ${LIMITLESS_PS5X360_STAGE:-} ]]; then
    runtime="$LIMITLESS_PS5X360_STAGE/ps5x360.bin"
    [[ -s $runtime && -d $LIMITLESS_PS5X360_STAGE/assets ]] || {
        echo "The patched PS5X360 executable and assets are required in LIMITLESS_PS5X360_STAGE" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/ps5x360.bin"
    mkdir -p "$app/assets/ps5x360"
    cp -a "$LIMITLESS_PS5X360_STAGE/assets/." "$app/assets/ps5x360/"
fi
if [[ -n ${LIMITLESS_PSP5_STAGE:-} ]]; then
    runtime="$LIMITLESS_PSP5_STAGE/eboot.bin"
    [[ -s $runtime && -d $LIMITLESS_PSP5_STAGE/assets ]] || {
        echo "The patched PSP5 executable and assets are required in LIMITLESS_PSP5_STAGE" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/psp5.bin"
    mkdir -p "$app/psp5"
    for directory in assets ui framegen licenses; do
        [[ ! -d $LIMITLESS_PSP5_STAGE/$directory ]] ||
            cp -a "$LIMITLESS_PSP5_STAGE/$directory" "$app/psp5/"
    done
fi
if [[ -n ${LIMITLESS_SWANSTATION_STAGE:-} ]]; then
    runtime="$LIMITLESS_SWANSTATION_STAGE/eboot.bin"
    [[ -s $runtime && -d $LIMITLESS_SWANSTATION_STAGE/assets ]] || {
        echo "The patched SwanStationPS5 executable and assets are required in LIMITLESS_SWANSTATION_STAGE" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/swanstation.bin"
    mkdir -p "$app/swanstation"
    cp -a "$LIMITLESS_SWANSTATION_STAGE/assets" "$app/swanstation/"
    if [[ -d $LIMITLESS_SWANSTATION_STAGE/licenses ]]; then
        cp -a "$LIMITLESS_SWANSTATION_STAGE/licenses" "$app/swanstation/"
    fi
fi
if [[ -n ${LIMITLESS_PORPOISE_STAGE:-} ]]; then
    runtime="$LIMITLESS_PORPOISE_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_PORPOISE_STAGE/cores/dolphin_libretro.so &&
        -d $LIMITLESS_PORPOISE_STAGE/system/dolphin-emu/Sys ]] || {
        echo "The patched Porpoise executable, Dolphin core, and Sys data are required in LIMITLESS_PORPOISE_STAGE" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/porpoise.bin"
    mkdir -p "$app/porpoise-runtime"
    for directory in assets cores info system porpoise licenses; do
        [[ ! -d $LIMITLESS_PORPOISE_STAGE/$directory ]] ||
            cp -a "$LIMITLESS_PORPOISE_STAGE/$directory" "$app/porpoise-runtime/"
    done
fi
if [[ -n ${LIMITLESS_PS5SX2_STAGE:-} ]]; then
    runtime="$LIMITLESS_PS5SX2_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_PS5SX2_STAGE/resources/GameIndex.yaml &&
        -d $LIMITLESS_PS5SX2_STAGE/resources/shaders && -s $LIMITLESS_PS5SX2_STAGE/COPYING.GPLv3 ]] || {
        echo "The patched PS5SX2 executable, resources, and license are required in LIMITLESS_PS5SX2_STAGE" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/ps5sx2.bin"
    mkdir -p "$app/ps5sx2"
    cp -a "$LIMITLESS_PS5SX2_STAGE/resources" "$LIMITLESS_PS5SX2_STAGE/COPYING.GPLv3" "$app/ps5sx2/"
fi
if [[ -n ${LIMITLESS_XPSEMU_STAGE:-} ]]; then
    runtime="$LIMITLESS_XPSEMU_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_XPSEMU_STAGE/LICENSE ]] || {
        echo "The patched XPSemu executable and license are required in LIMITLESS_XPSEMU_STAGE" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/xpsemu.bin"
    mkdir -p "$app/xpsemu"
    cp "$LIMITLESS_XPSEMU_STAGE/LICENSE" "$app/xpsemu/"
    [[ ! -s $LIMITLESS_XPSEMU_STAGE/imports.txt ]] ||
        cp "$LIMITLESS_XPSEMU_STAGE/imports.txt" "$app/xpsemu/"
    for directory in licenses mods framegen; do
        [[ ! -d $LIMITLESS_XPSEMU_STAGE/$directory ]] ||
            cp -a "$LIMITLESS_XPSEMU_STAGE/$directory" "$app/xpsemu/"
    done
fi
if [[ -n ${LIMITLESS_EGLANTINE_STAGE:-} ]]; then
    runtime="$LIMITLESS_EGLANTINE_STAGE/eboot.bin"
    [[ -s $runtime && -d $LIMITLESS_EGLANTINE_STAGE/ui &&
        -s $LIMITLESS_EGLANTINE_STAGE/LICENSE ]] || {
        echo "The patched EglantinePS5 executable, UI assets, and license are required in LIMITLESS_EGLANTINE_STAGE" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/eglantine.bin"
    mkdir -p "$app/eglantine"
    cp -a "$LIMITLESS_EGLANTINE_STAGE/ui" "$LIMITLESS_EGLANTINE_STAGE/LICENSE" "$app/eglantine/"
fi
if [[ -n ${LIMITLESS_VITA3K_STAGE:-} ]]; then
    runtime="$LIMITLESS_VITA3K_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_VITA3K_STAGE/COPYING.txt &&
        -d $LIMITLESS_VITA3K_STAGE/shaders-builtin && -d $LIMITLESS_VITA3K_STAGE/data ]] || {
        echo "Vita3K needs a signed PS5 runtime, shaders, data, and its license" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/vita3k.bin"
    mkdir -p "$app/vita3k"
    cp -a "$LIMITLESS_VITA3K_STAGE/"{COPYING.txt,shaders-builtin,data} "$app/vita3k/"
    if [[ -d $LIMITLESS_VITA3K_STAGE/icons ]]; then
        cp -a "$LIMITLESS_VITA3K_STAGE/icons" "$app/vita3k/"
    fi
fi
if [[ -n ${LIMITLESS_CHIRAL_STAGE:-} ]]; then
    runtime="$LIMITLESS_CHIRAL_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_CHIRAL_STAGE/licenses/chiral-ftp-GPL-3.0.txt ]] || exit 2
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/chiral-ftp.bin"
    mkdir -p "$app/chiral-ftp"
    cp -a "$LIMITLESS_CHIRAL_STAGE/licenses" "$app/chiral-ftp/"
fi
if [[ -n ${LIMITLESS_ARTSWAP_STAGE:-} ]]; then
    runtime="$LIMITLESS_ARTSWAP_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_ARTSWAP_STAGE/artswapd.elf &&
        -s $LIMITLESS_ARTSWAP_STAGE/LEGAL.txt ]] || exit 2
    "$tool" self --inspect --file "$runtime"
    if ! cmp -s "$root/runtime/libc.prx" "$LIMITLESS_ARTSWAP_STAGE/sce_module/libc.prx"; then
        echo "Art Swap must use the same libc.prx as Limitless" >&2
        exit 2
    fi
    cp "$runtime" "$app/artswap.bin"
    mkdir -p "$app/artswap"
    cp -a "$LIMITLESS_ARTSWAP_STAGE/"{artswapd.elf,assets,shaders,licenses,LEGAL.txt} "$app/artswap/"
fi
if [[ -n ${LIMITLESS_GARLIC_STAGE:-} ]]; then
    runtime="$LIMITLESS_GARLIC_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_GARLIC_STAGE/strings/payloads/garlic-savemgr.elf &&
        -s $LIMITLESS_GARLIC_STAGE/LICENSE ]] || exit 2
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/garlic.bin"
    mkdir -p "$app/garlic"
    cp -a "$LIMITLESS_GARLIC_STAGE/"{assets,strings,sce_sys,LICENSE,THIRD_PARTY_NOTICES.md} "$app/garlic/"
fi
if [[ -n ${LIMITLESS_SUPERMODEL_STAGE:-} ]]; then
    runtime="$LIMITLESS_SUPERMODEL_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_SUPERMODEL_STAGE/assets/Config/Games.xml &&
        -s $LIMITLESS_SUPERMODEL_STAGE/licenses/LICENSE-Supermodel.txt ]] || exit 2
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/supermodel.bin"
    mkdir -p "$app/supermodel"
    cp -a "$LIMITLESS_SUPERMODEL_STAGE/"{assets,licenses} "$app/supermodel/"
fi
if [[ -n ${LIMITLESS_FCEUXS5_STAGE:-} ]]; then
    runtime="$LIMITLESS_FCEUXS5_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_FCEUXS5_STAGE/LICENSE && -s $LIMITLESS_FCEUXS5_STAGE/COPYING ]] || exit 2
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/fceuxs5.bin"
    mkdir -p "$app/fceuxs5"
    cp "$LIMITLESS_FCEUXS5_STAGE/"{LICENSE,COPYING} "$app/fceuxs5/"
fi
if [[ -n ${LIMITLESS_CAPYMOBILE_STAGE:-} ]]; then
    runtime="$LIMITLESS_CAPYMOBILE_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_CAPYMOBILE_STAGE/licenses/LICENSE-Capy-Mobile.txt &&
        -s $LIMITLESS_CAPYMOBILE_STAGE/licenses/LICENSE-noJMe.txt ]] || {
        echo "The patched Capy Mobile executable and licenses are required" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/capymobile.bin"
    mkdir -p "$app/capymobile"
    cp -a "$LIMITLESS_CAPYMOBILE_STAGE/licenses" "$app/capymobile/"
fi
if [[ -n ${LIMITLESS_FURRY5ZX_STAGE:-} ]]; then
    runtime="$LIMITLESS_FURRY5ZX_STAGE/eboot.bin"
    [[ -s $runtime && -d $LIMITLESS_FURRY5ZX_STAGE/assets &&
        -s $LIMITLESS_FURRY5ZX_STAGE/LICENSE ]] || {
        echo "The patched Furry5ZX executable, assets, and license are required" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/furry5zx.bin"
    mkdir -p "$app/furry5zx"
    cp -a "$LIMITLESS_FURRY5ZX_STAGE/"{assets,LICENSE,LICENSE-MBEDTLS,LICENSE-SPECTRAL,THIRD_PARTY_NOTICES.md} "$app/furry5zx/"
fi
if [[ -n ${LIMITLESS_RUFFLE_STAGE:-} ]]; then
    runtime="$LIMITLESS_RUFFLE_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_RUFFLE_STAGE/LICENSE && -s $LIMITLESS_RUFFLE_STAGE/LICENSE-RUFFLE.md ]] || {
        echo "The patched Ruffle executable and licenses are required" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/ruffle.bin"
    mkdir -p "$app/ruffle"
    cp "$LIMITLESS_RUFFLE_STAGE/"{LICENSE,LICENSE-RUFFLE.md} "$app/ruffle/"
fi
if [[ -n ${LIMITLESS_ARCADE_STAGE:-} ]]; then
    runtime="$LIMITLESS_ARCADE_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_ARCADE_STAGE/assets/mame-metadata.tsv &&
        -s $LIMITLESS_ARCADE_STAGE/LICENSE && -s $LIMITLESS_ARCADE_STAGE/THIRD-PARTY.md ]] || {
        echo "The Arcade PS5 launcher build, driver metadata, and licenses are required" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/arcade.bin"
    mkdir -p "$app/arcade"
    cp -a "$LIMITLESS_ARCADE_STAGE/"{assets,LICENSE,THIRD-PARTY.md} "$app/arcade/"
fi
for handheld in gbax gbcx; do
    if [[ $handheld == gbax ]]; then
        stage=${LIMITLESS_GBAX_STAGE:-}
    else
        stage=${LIMITLESS_GBCX_STAGE:-}
    fi
    [[ -n $stage ]] || continue
    runtime="$stage/eboot.bin"
    [[ -s $runtime && -s $stage/licenses/mGBA-MPL-2.0.txt && -s $stage/licenses/GPLv3.txt ]] || {
        echo "The patched $handheld executable and licenses are required" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/$handheld.bin"
    mkdir -p "$app/$handheld"
    cp -a "$stage/licenses" "$app/$handheld/"
done
if [[ -n ${LIMITLESS_STELLA_STAGE:-} ]]; then
    runtime="$LIMITLESS_STELLA_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_STELLA_STAGE/licenses/COPYING.txt ]] || {
        echo "The patched Stella executable and licenses are required" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/stella.bin"
    mkdir -p "$app/stella"
    cp -a "$LIMITLESS_STELLA_STAGE/licenses" "$app/stella/"
fi
if [[ -n ${LIMITLESS_YMIRSTATION_STAGE:-} ]]; then
    runtime="$LIMITLESS_YMIRSTATION_STAGE/eboot.bin"
    [[ -s $runtime && -d $LIMITLESS_YMIRSTATION_STAGE/assets &&
        -s $LIMITLESS_YMIRSTATION_STAGE/licenses/LICENSE-SwanStationPS5.txt &&
        -s $LIMITLESS_YMIRSTATION_STAGE/licenses/LICENSE-Ymir.txt ]] || {
        echo "The patched YmirStation executable, assets, and license are required" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/ymirstation.bin"
    mkdir -p "$app/ymirstation"
    cp -a "$LIMITLESS_YMIRSTATION_STAGE/"{assets,licenses} "$app/ymirstation/"
fi
if [[ -n ${LIMITLESS_PSGOPHER_STAGE:-} ]]; then
    runtime="$LIMITLESS_PSGOPHER_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_PSGOPHER_STAGE/LICENSE.txt &&
        -s $LIMITLESS_PSGOPHER_STAGE/NOTICE.txt &&
        -s $LIMITLESS_PSGOPHER_STAGE/gamedata/expansion-pak.tsv ]] || {
        echo "The patched PSGopher executable, game data, and notices are required" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/psgopher.bin"
    mkdir -p "$app/psgopher/sce_sys"
    cp -a "$LIMITLESS_PSGOPHER_STAGE/"{gamedata,art,licenses,LICENSE.txt,NOTICE.txt} "$app/psgopher/"
    cp "$LIMITLESS_PSGOPHER_STAGE/sce_sys/param.json" "$app/psgopher/sce_sys/"
fi
if [[ -n ${LIMITLESS_FBNEO_STAGE:-} ]]; then
    runtime="$LIMITLESS_FBNEO_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_FBNEO_STAGE/LICENSE.md &&
        -s $LIMITLESS_FBNEO_STAGE/neo-geo.txt && -s $LIMITLESS_FBNEO_STAGE/neo-geo-pocket.txt ]] || {
        echo "The patched FBNeo executable, license, and Neo Geo game list are required" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/fbneo.bin"
    mkdir -p "$app/fbneo"
    cp "$LIMITLESS_FBNEO_STAGE/LICENSE.md" "$LIMITLESS_FBNEO_STAGE/"neo-geo*.txt "$app/fbneo/"
fi
if [[ -n ${LIMITLESS_BEETLEPCE_STAGE:-} ]]; then
    runtime="$LIMITLESS_BEETLEPCE_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_BEETLEPCE_STAGE/COPYING ]] || {
        echo "The patched Beetle PCE executable and license are required" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/beetlepce.bin"
    mkdir -p "$app/beetlepce"
    cp "$LIMITLESS_BEETLEPCE_STAGE/COPYING" "$app/beetlepce/"
fi
if [[ -n ${LIMITLESS_SNES9X_STAGE:-} ]]; then
    runtime="$LIMITLESS_SNES9X_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_SNES9X_STAGE/LICENSE ]] || {
        echo "The patched Snes9x executable and license are required" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/snes9x.bin"
    mkdir -p "$app/snes9x"
    cp "$LIMITLESS_SNES9X_STAGE/LICENSE" "$app/snes9x/"
fi
if [[ -n ${LIMITLESS_GENPLUSGX_STAGE:-} ]]; then
    runtime="$LIMITLESS_GENPLUSGX_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_GENPLUSGX_STAGE/LICENSE.txt ]] || {
        echo "The patched Genesis Plus GX executable and license are required" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/genplusgx.bin"
    mkdir -p "$app/genplusgx"
    cp "$LIMITLESS_GENPLUSGX_STAGE/LICENSE.txt" "$app/genplusgx/"
fi
if [[ -n ${LIMITLESS_PSFLYCAST_STAGE:-} ]]; then
    runtime="$LIMITLESS_PSFLYCAST_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_PSFLYCAST_STAGE/LICENSE &&
        -s $LIMITLESS_PSFLYCAST_STAGE/certs/cacert.pem ]] || {
        echo "The patched PSFlyCast executable, license, and certificates are required in LIMITLESS_PSFLYCAST_STAGE" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/psflycast.bin"
    mkdir -p "$app/psflycast"
    cp -a "$LIMITLESS_PSFLYCAST_STAGE/LICENSE" "$LIMITLESS_PSFLYCAST_STAGE/certs" "$app/psflycast/"
fi
if [[ -n ${LIMITLESS_PLAYTENDOH_STAGE:-} ]]; then
    runtime="$LIMITLESS_PLAYTENDOH_STAGE/eboot.bin"
    [[ -s $runtime && -s $LIMITLESS_PLAYTENDOH_STAGE/LICENSE &&
        -s $LIMITLESS_PLAYTENDOH_STAGE/assets/mihawkgen/network.fgw &&
        -s $LIMITLESS_PLAYTENDOH_STAGE/assets/ui/fonts/lexend.sdf &&
        -d $LIMITLESS_PLAYTENDOH_STAGE/assets/cemu/gameProfiles ]] || {
        echo "The bundled Playtendoh executable and assets are required in LIMITLESS_PLAYTENDOH_STAGE" >&2
        exit 2
    }
    "$tool" self --inspect --file "$runtime"
    cp "$runtime" "$app/playtendoh.bin"
    mkdir -p "$app/playtendoh"
    cp -a "$LIMITLESS_PLAYTENDOH_STAGE/assets" "$LIMITLESS_PLAYTENDOH_STAGE/LICENSE" "$app/playtendoh/"
fi
# ORION's launch helper: a payload for the console's ELF loader, built with the
# payload SDK and shipped in the app folder (see payload/launcher/main.c).
bash "$root/payload/launcher/build.sh" "$sdk_root" "$app/assets/payloads/orion-launcher.elf"
# And the autostart payload, for a jailbreak's autoloader (payload/autostart/main.c).
bash "$root/payload/autostart/build.sh" "$sdk_root" "$app/assets/payloads/orion-autostart.elf"
# And the rest-mode watcher ORION starts itself (payload/resume/main.c).
bash "$root/payload/resume/build.sh" "$sdk_root" "$app/assets/payloads/orion-resume.elf"
# And the reader of the system's play time, with PacBrew's SQLite (payload/playtime/main.c).
bash "$root/payload/playtime/build.sh" "$sdk_root" "$pacbrew_root" \
    "$app/assets/payloads/orion-playtime.elf"
# And the package installer's go-between (payload/pkginstall/main.c).
bash "$root/payload/pkginstall/build.sh" "$sdk_root" "$app/assets/payloads/orion-pkginstall.elf"
# And the server that shares the console's drives with PCs (payload/smbshare/main.c).
bash "$root/payload/smbshare/build.sh" "$sdk_root" "$app/assets/payloads/orion-smbshare.elf"
# Directory listing returns nothing under /app0 on the console, so each
# audio folder carries an index of its files (read by save::list_files).
for dir in "$app/assets/audio/music" "$app"/assets/audio/sfx/*/; do
    [[ -d $dir ]] || continue
    (cd "$dir" && find . -maxdepth 1 -type f ! -name index.txt -printf '%f\n' | LC_ALL=C sort > index.txt)
done

[[ -f $root/runtime/libc.prx ]] || bash "$root/tools/rebuild-libc.sh"
(cd "$root/runtime" && sha256sum --check --strict libc.prx.sha256)
runtime_modules=("$root/runtime/libc.prx")
additional_runtime=()
[[ -z ${APP_RUNTIME_MODULES:-} ]] || read -r -a additional_runtime <<< "$APP_RUNTIME_MODULES"
for source in "${additional_runtime[@]}"; do
    [[ $source =~ ^\.local/runtime/[A-Za-z0-9._-]+\.prx$ && -f $root/$source ]] || {
        echo "invalid runtime module: $source" >&2; exit 2;
    }
    runtime_modules+=("$root/$source")
done
declare -A runtime_names=()
for input in "${runtime_modules[@]}"; do
    name=${input##*/}
    [[ $name =~ ^[A-Za-z0-9._-]+\.prx$ && -z ${runtime_names[$name]+present} ]] || {
        echo "invalid or duplicate runtime module name: $name" >&2; exit 2;
    }
    runtime_names[$name]=present
    magic=$(python3 - "$input" <<'PY'
import struct, sys
with open(sys.argv[1], "rb") as stream:
    print(f"{struct.unpack('<I', stream.read(4))[0]:08x}")
PY
)
    if [[ $magic == 1d3d154f || $magic == eef51454 ]]; then
        cp "$input" "$app/sce_module/$name"
    else
        "$tool" self --sign --in "$input" --out "$app/sce_module/$name"
    fi
    "$tool" self --inspect --file "$app/sce_module/$name"
done
"$tool" self --inspect --file "$app/eboot.bin"

printf '==> [zip] Archiving the application folder\n'
(cd "$dist" && python3 -m zipfile -c "$title_id.zip" "$title_id")
# Every entry stored as 0777: the console only starts an app whose files are open to all.
python3 "$root/tools/zip-open-modes.py" "$dist/$title_id.zip"

printf 'Build complete.\nApp folder: %s\n' "$app"
printf 'Folder ZIP: %s\n' "$dist/$title_id.zip"
