#!/usr/bin/env bash
# android/tools/check_api_compat.sh: will the native libraries of this build load on Android 10 (API 29)?
#
# For every .so given (an APK, a folder, or the files themselves) it lists the dynamic symbols the library needs from
# outside itself and checks that each one is defined by
#   - the NDK's stub libraries for the chosen API level (libc, libm, libdl, liblog, libandroid, libvulkan, ... - what the
#     phone's system provides at that level), or
#   - another library shipped in the same APK / folder;
# and that every DT_NEEDED library exists in one of those two places.
# A symbol that fails this is one Android 10 doesn't have: dlopen would fail with "cannot locate symbol" there (or the
# app would crash at the first call, for a lazily bound one). Weak undefined symbols are not counted: they resolve to
# null when absent, which is what the code that checks for them with dlsym / a null test expects.
#
# It reads the libraries' dynamic symbol tables only. It does not run anything, and it can't see a symbol looked up at
# run time with dlsym (those are guarded in the source: runtime/platform/android.c, nvn/vulkan/device.c), a Java API
# (that is gradlew lintStandardRelease), or how a driver behaves.
#
# usage: android/tools/check_api_compat.sh [-a API] [-n NDK] [-A allowlist] [-r] <app.apk | folder | lib.so>...
#   -a API        the API level whose stubs are checked against (default 29)
#   -n NDK        the NDK folder (default: $ANDROID_NDK_ROOT, $ANDROID_NDK, or $ANDROID_HOME/ndk/30.0.16248370)
#   -A allowlist  lines "symbol", "libname.so:symbol" or "NEEDED:libname.so"; # starts a comment
#                 (default: android/tools/api_compat_allow.txt next to this script)
#   -r            report only: always exit 0
# environment (tests): NM, READELF, STUBS_DIR override the tools and the stubs folder.
# exit: 0 all resolved, 1 something unresolved, 2 could not check (no tools / stubs / libraries).
set -uo pipefail
export LC_ALL=C  # (sort and comm agree on the order)

API=29
NDK=""
ALLOW="$(cd "$(dirname "$0")" && pwd)/api_compat_allow.txt"
REPORT_ONLY=0
while getopts "a:n:A:rh" o; do
    case $o in
        a) API=$OPTARG ;;
        n) NDK=$OPTARG ;;
        A) ALLOW=$OPTARG ;;
        r) REPORT_ONLY=1 ;;
        *) sed -n '2,/^set -uo/p' "$0" | sed '$d' | sed 's/^# \{0,1\}//'; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
[ $# -gt 0 ] || { echo "usage: $0 [-a API] [-n NDK] [-A allowlist] [-r] <app.apk | folder | lib.so>..." >&2; exit 2; }

if [ -z "$NDK" ]; then
    for c in "${ANDROID_NDK_ROOT:-}" "${ANDROID_NDK:-}" "${ANDROID_NDK_HOME:-}" "${ANDROID_HOME:-${ANDROID_SDK_ROOT:-/nonexistent}}/ndk/30.0.16248370"; do
        [ -n "$c" ] && [ -d "$c" ] && { NDK=$c; break; }
    done
fi
TC=""
if [ -n "$NDK" ]; then TC=$(ls -d "$NDK"/toolchains/llvm/prebuilt/* 2>/dev/null | head -1); fi
NM=${NM:-}
READELF=${READELF:-}
if [ -z "$NM" ]; then
    if [ -n "$TC" ] && [ -x "$TC/bin/llvm-nm" ]; then NM=$TC/bin/llvm-nm; else NM=$(command -v llvm-nm || command -v nm || true); fi
fi
if [ -z "$READELF" ]; then
    if [ -n "$TC" ] && [ -x "$TC/bin/llvm-readelf" ]; then READELF=$TC/bin/llvm-readelf; else READELF=$(command -v llvm-readelf || command -v readelf || true); fi
fi
STUBS=${STUBS_DIR:-}
[ -n "$STUBS" ] || { [ -n "$TC" ] && STUBS=$TC/sysroot/usr/lib/aarch64-linux-android/$API; }
[ -n "$NM" ] && [ -n "$READELF" ] || { echo "check_api_compat: no nm / readelf (the NDK's llvm-nm, llvm-readelf)" >&2; exit 2; }
[ -d "${STUBS:-/nonexistent}" ] || { echo "check_api_compat: no stubs for API $API (looked in '${STUBS:-<no NDK>}'; -n NDK)" >&2; exit 2; }

W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
mkdir -p "$W/libs"

# the libraries to check: APKs unpacked (lib/arm64-v8a), folders searched, files as they are
n=0
for a in "$@"; do
    if [ -d "$a" ]; then
        while IFS= read -r f; do n=$((n + 1)); cp "$f" "$W/libs/$(printf '%04d' $n)__$(basename "$f")"; done < <(find "$a" -type f -name '*.so')
    elif [ "${a##*.}" = "apk" ]; then
        d=$(mktemp -d "$W/apk.XXXXXX")
        unzip -q -o "$a" 'lib/arm64-v8a/*' -d "$d" 2>/dev/null || { echo "check_api_compat: no lib/arm64-v8a in $a" >&2; exit 2; }
        while IFS= read -r f; do n=$((n + 1)); cp "$f" "$W/libs/$(printf '%04d' $n)__$(basename "$f")"; done < <(find "$d" -type f -name '*.so')
    elif [ -f "$a" ]; then
        n=$((n + 1)); cp "$a" "$W/libs/$(printf '%04d' $n)__$(basename "$a")"
    else
        echo "check_api_compat: $a: no such file or folder" >&2; exit 2
    fi
done
ls "$W/libs"/*.so >/dev/null 2>&1 || { echo "check_api_compat: no .so files to check" >&2; exit 2; }

# "name@VERSION" -> "name"
syms_def() { "$NM" -D --defined-only "$1" 2>/dev/null | awk 'NF>=2 {print $NF}' | sed 's/@.*$//'; }
syms_undef() { "$NM" -D --undefined-only "$1" 2>/dev/null | awk 'NF==2 && $1=="U" {print $2}' | sed 's/@.*$//'; }
needed() { "$READELF" -d "$1" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\].*/\1/p'; }
real_name() { basename "$1" | sed 's/^[0-9]*__//'; }

# what is provided: the stubs' and the shipped libraries' exports, and their file names
: > "$W/provided.txt"
: > "$W/libnames.txt"
for s in "$STUBS"/*.so; do [ -f "$s" ] || continue; syms_def "$s" >> "$W/provided.txt"; basename "$s" >> "$W/libnames.txt"; done
# (libc++_shared.so sits beside the per-API folders: an app that links the shared C++ library ships it)
[ -f "$STUBS/../libc++_shared.so" ] && [ ! -f "$STUBS/libc++_shared.so" ] && { syms_def "$STUBS/../libc++_shared.so" >> "$W/provided.txt"; echo libc++_shared.so >> "$W/libnames.txt"; }
for l in "$W/libs"/*.so; do syms_def "$l" >> "$W/provided.txt"; real_name "$l" >> "$W/libnames.txt"; done
sort -u -o "$W/provided.txt" "$W/provided.txt"
sort -u -o "$W/libnames.txt" "$W/libnames.txt"
echo "check_api_compat: API $API stubs ($(ls "$STUBS"/*.so 2>/dev/null | wc -l) libraries, $(wc -l < "$W/provided.txt") symbols with the shipped ones), $(ls "$W/libs"/*.so | wc -l) libraries checked"

# the allowlist: symbols as "sym" or "lib:sym" (also "NEEDED:lib")
: > "$W/allow.txt"
[ -f "$ALLOW" ] && sed -e 's/#.*$//' -e 's/[[:space:]]*$//' -e 's/^[[:space:]]*//' "$ALLOW" | grep -v '^$' > "$W/allow.txt" || true

bad=0
for l in "$W/libs"/*.so; do
    name=$(real_name "$l")
    syms_undef "$l" | sort -u > "$W/u.txt"
    comm -23 "$W/u.txt" "$W/provided.txt" > "$W/missing.txt"
    needed "$l" | sort -u > "$W/n.txt"
    comm -23 "$W/n.txt" "$W/libnames.txt" | sed 's/^/NEEDED:/' > "$W/missing_needed.txt"
    : > "$W/report.txt"
    while IFS= read -r s; do
        [ -n "$s" ] || continue
        if grep -qxF -e "$s" -e "$name:$s" "$W/allow.txt"; then continue; fi
        echo "  $s" >> "$W/report.txt"
    done < "$W/missing.txt"
    while IFS= read -r s; do
        [ -n "$s" ] || continue
        if grep -qxF -e "$s" -e "$name:$s" "$W/allow.txt"; then continue; fi
        echo "  $s (a library API $API doesn't have, and none shipped)" >> "$W/report.txt"
    done < "$W/missing_needed.txt"
    if [ -s "$W/report.txt" ]; then
        bad=$((bad + 1))
        echo "UNRESOLVED on API $API in $name:"
        cat "$W/report.txt"
    fi
done

if [ "$bad" -eq 0 ]; then
    echo "check_api_compat: OK - every symbol and library the checked .so files need exists at API $API"
    exit 0
fi
echo "check_api_compat: $bad library(ies) need what API $API lacks (above). Android 10 would refuse to load them."
[ "$REPORT_ONLY" -eq 1 ] && exit 0
exit 1
