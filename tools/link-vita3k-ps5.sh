#!/usr/bin/env bash
set -euo pipefail
if [[ $# -ne 6 ]]; then
    echo "Usage: $0 BUILD SDK SDK_SOURCE VULKAN RADV_ARCHIVE PS5_PORTS" >&2
    exit 2
fi
build=$(realpath "$1")
sdk=$(realpath "$2")
sdk_source=$(realpath "$3")
vulkan=$(realpath "$4")
archive=$(realpath "$5")
ports="$(realpath "$6")/lib"
native="$vulkan/tooling/native"
target="$build/ps5"
mkdir -p "$target"
cd "$build"
source "$vulkan/tools/radv-link.sh"
radv_link_recipe "$vulkan" "$sdk" "$archive"
radv_link_flags+=(--defsym=ZSTD_trace_decompress_begin=0 --defsym=ZSTD_trace_decompress_end=0)
cat > "$target/vita-local.map" <<'EOF'
{
  local: fnmatch; gai_strerror; gethostbyname; getnameinfo; isatty; pathconf; setsid; vfork;
};
EOF
for name in gai_strerror gethostbyname getnameinfo isatty setsid; do
  radv_link_flags+=("--defsym=$name=ps5_$name")
done
radv_inputs=()
for argument in "${radv_link_inputs[@]}"; do
  case "$argument" in --start-group|--end-group) ;; *) radv_inputs+=("$argument") ;; esac
done
compiler="$sdk/bin/prospero-clang"
"$sdk/bin/prospero-clang++" -std=c++20 -O2 -fno-exceptions -fno-rtti -c "$native/app_crt.cpp" -o "$target/app_crt.o"
for stub in libSceAgc:agc libSceAgcDriver:agc_driver; do
  name=${stub%:*}
  "$compiler" -std=c11 -O2 -fPIC -c "$vulkan/vendor/ps5/sdk/stubs/${stub#*:}_canary_link_stub.c" -o "$target/$name.o"
  "$sdk/bin/prospero-lld" --shared -soname "$name.prx" -o "$target/$name.so" "$target/$name.o"
done
cat > "$target/display.c" <<'EOF'
#include <stdint.h>
#include <stddef.h>
int sceVideoOutSubmitChangeBufferAttribute2(int32_t handle, int32_t set, const void *attribute, const void *options);
int sceVideoOutGetOutputStatus(int32_t handle, void *status);
int ps5_title_videoout_change_attribute(int32_t handle, int32_t set, const void *attribute) {
    return sceVideoOutSubmitChangeBufferAttribute2(handle, set, attribute, NULL);
}
int ps5_title_videoout_output_status(int32_t handle, void *status) {
    return sceVideoOutGetOutputStatus(handle, status);
}
int ps5_title_videoout_vrr_unpeg(int32_t handle) { (void)handle; return -1; }
void ps5_title_thread_named(const char *name) { (void)name; }
void ps5_title_breadcrumb(const char *text) { (void)text; }
EOF
"$compiler" -std=c11 -O2 -c "$target/display.c" -o "$target/display.o"
sed '/^#include <wctype.h>/a #undef towupper\n#undef towlower\n#undef iswctype' \
  "$sdk_source/libc/fnmatch.c" > "$target/fnmatch.c"
"$compiler" -std=gnu11 -O2 -c "$target/fnmatch.c" -o "$target/fnmatch.o"
# The upstream target provides the static link order. The PS5 link below
# supplies the platform CRT, RADV and console module imports.
mapfile -t inputs < <(ninja -t commands vita3k | tail -1 | python3 -c '
import shlex
import sys
for item in shlex.split(sys.stdin.read()):
    if item.endswith((".a", ".o")) and not item.endswith("/libz.a"):
        print(item)
')
targets=()
for input in "${inputs[@]}"; do
    [[ $input = /* ]] || targets+=("$input")
done
[[ ${#targets[@]} -gt 0 ]] || { echo "No Vita3K build targets found" >&2; exit 2; }
ninja -j "${BUILD_JOBS:-4}" "${targets[@]}"
for input in "${inputs[@]}"; do
    [[ -s $input ]] || { echo "Missing linker input $input" >&2; exit 2; }
done
"$sdk/bin/prospero-lld" "${radv_linker_script[@]}" --eh-frame-hdr "${radv_link_flags[@]}" \
  --version-script "$native/app-symbols.map" --version-script "$target/vita-local.map" --exclude-libs=ALL --error-limit=0 \
  -e _start -o "$target/vita3k-pie.elf" "$target/app_crt.o" "$target/display.o" "$target/fnmatch.o" \
  "$target/libSceAgc.so" "$target/libSceAgcDriver.so" \
  --start-group "${inputs[@]}" "$ports"/{libbz2,liblzma,libzstd,libvpx,libx264,libopus,libwebp,libwebpmux,libsharpyuv,libpsl,libiconv,libmp3lame,libogg,libvorbis,libvorbisenc,libtheoraenc,libtheoradec,libfreetype}.a "${radv_inputs[@]}" --end-group \
  --as-needed "$sdk"/target/lib/*.so
missing=$(comm -23 \
    <("$sdk/bin/llvm-nm" -D --undefined-only "$target/vita3k-pie.elf" |
      awk '$1 == "U" { sub(/@.*/, "", $2); print $2 }' | sort -u) \
    <(for library in "$sdk"/target/lib/*.so "$target"/libSceAgc*.so; do
          case ${library##*/} in libkernel_sys.so|libScePosixForWebKit.so) continue ;; esac
          "$sdk/bin/llvm-nm" -D --defined-only "$library" | awk '{ print $NF }'
      done | sort -u))
if [[ -n $missing ]]; then
    printf 'Unresolved console imports:\n%s\n' "$missing" >&2
    exit 1
fi
"${LLVM_STRIP:-llvm-strip}" --strip-debug "$target/vita3k-pie.elf"
"$vulkan/build/host/ps5-native-tool" link --in "$target/vita3k-pie.elf" --out "$target/eboot.elf" \
  --stub-dir "$sdk/target/lib" --stub "$target/libSceAgc.so" --stub "$target/libSceAgcDriver.so" \
  --module-sdk 0x02000009 --companion-sdk 0x08050001 --file-name eboot.elf
"$vulkan/build/host/ps5-native-tool" self --sign --in "$target/eboot.elf" --out "$target/eboot.bin" --magic 0x1D3D154F
"$vulkan/build/host/ps5-native-tool" self --inspect --file "$target/eboot.bin"
