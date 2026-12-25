#!/usr/bin/env bash
# Pack the release archive of the C++ SDK for the target the kernel was
# fetched for:
#
#   dist/sawabona-sdk-cpp-<version>-<target>.tar.gz
#
# with one top-level directory, sawabona-sdk-cpp-<version>-<target>/. The
# archive is self-contained: the facade is compiled against one C SDK and
# mirrors its results, so it ships with the C SDK it was built for rather than
# asking for a second archive that could be another version.
#
#   include/sawabona.hpp                this SDK
#   include/sawabona.h                  the C SDK
#   include/sawabona_proof.h            the kernel's header, byte for byte
#   lib/libsawabona_cpp.a               this SDK (static)
#   lib/libsawabona.a                   the C SDK (static)
#   lib/libsawabona_proof_ffi.{so,a}    the kernel, as released (shared + static)
#   lib/native-static-libs.txt          what the static kernel needs after it
#   lib/pkgconfig/sawabona-sdk-cpp.pc   pkg-config --cflags --libs sawabona-sdk-cpp
#   lib/pkgconfig/sawabona-sdk.pc       the C SDK's, which the one above requires
#   lib/cmake/SawabonaSdkCpp/           find_package(SawabonaSdkCpp)
#   lib/cmake/SawabonaSdk/              the C SDK's, which the one above loads
#   examples/                           the program the consumer smoke test builds
#   LICENSE NOTICE README.md RELEASE-NOTES.md BUILD-INFO
#
# Run after `make c-sdk all` (or `make dist`, which does both). Only a kernel
# that scripts/fetch-ffi.sh fetched and checked is packed.
#
# Usage: scripts/package.sh <version> <c-sdk-version> <c-sdk-dir> [ffi-prefix]
# Env:   SOURCE_DATE_EPOCH  archive timestamps (default: the last commit's time)
set -euo pipefail

version="${1:?usage: package.sh <version> <c-sdk-version> <c-sdk-dir> [ffi-prefix]}"
c_version="${2:?usage: package.sh <version> <c-sdk-version> <c-sdk-dir> [ffi-prefix]}"
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
csdk="$(cd "${3:?usage: package.sh <version> <c-sdk-version> <c-sdk-dir> [ffi-prefix]}" && pwd)"
ffi="${4:-third_party/sawabona-proof-ffi}"
case "$ffi" in /*) ;; *) ffi="$root/$ffi" ;; esac
cd "$root"

[ "$(cat VERSION)" = "$version" ] || {
  echo "error: VERSION says $(cat VERSION), asked to pack $version" >&2; exit 1; }
[ -f "docs/RELEASE-NOTES-$version.md" ] || {
  echo "error: no docs/RELEASE-NOTES-$version.md" >&2; exit 1; }
[ "$(cat "$csdk/VERSION" 2>/dev/null)" = "$c_version" ] || {
  echo "error: the C SDK at $csdk is not version $c_version" >&2; exit 1; }
[ -f "$ffi/.release" ] || {
  echo "error: $ffi was not fetched by scripts/fetch-ffi.sh (no .release)" >&2; exit 1; }
read -r _ ffi_version target _ < "$ffi/.release"
case "$target" in
  *-linux-gnu) dylib=libsawabona_proof_ffi.so ;;
  *-apple-darwin) dylib=libsawabona_proof_ffi.dylib ;;
  *) echo "error: no package layout for $target" >&2; exit 1 ;;
esac
for f in build/libsawabona_cpp.a "$csdk/build/libsawabona.a"; do
  [ -f "$f" ] || { echo "error: $f missing: run make c-sdk all" >&2; exit 1; }
done
# The C SDK was compiled against this kernel header.
cmp -s "$csdk/include/sawabona_proof.h" "$ffi/include/sawabona_proof.h" || {
  echo "error: the C SDK's sawabona_proof.h is not the fetched kernel's: run make c-sdk" >&2; exit 1; }
n=$(wc -l < "$ffi/NOTICE")
tail -n "$n" NOTICE | cmp -s - "$ffi/NOTICE" || {
  echo "error: NOTICE does not end with the kernel's NOTICE" >&2; exit 1; }
# The C SDK's own notice (its part above the kernel's) is carried in ours.
python3 -I - "$csdk/NOTICE" NOTICE <<'PY'
import sys
c = open(sys.argv[1], encoding="utf-8").read().split("\n---")[0].rstrip()
if c not in open(sys.argv[2], encoding="utf-8").read():
    sys.exit("error: NOTICE does not carry the C SDK's notice")
PY

name="sawabona-sdk-cpp-${version}-${target}"
stage="dist/stage/$name"
rm -rf dist/stage "dist/$name.tar.gz"
mkdir -p "$stage/include" "$stage/lib/pkgconfig" "$stage/lib/cmake/SawabonaSdk" \
         "$stage/lib/cmake/SawabonaSdkCpp" "$stage/examples"

install -m 0644 include/sawabona.hpp "$csdk/include/sawabona.h" \
        "$ffi/include/sawabona_proof.h" "$stage/include/"
install -m 0644 build/libsawabona_cpp.a "$csdk/build/libsawabona.a" \
        "$ffi/lib/libsawabona_proof_ffi.a" "$ffi/lib/native-static-libs.txt" "$stage/lib/"
install -m 0755 "$ffi/lib/$dylib" "$stage/lib/"

sed -e "s|@VERSION@|$c_version|g" "$csdk/packaging/sawabona-sdk.pc.in" \
    > "$stage/lib/pkgconfig/sawabona-sdk.pc"
sed -e "s|@VERSION@|$version|g" -e "s|@C_SDK_VERSION@|$c_version|g" \
    packaging/sawabona-sdk-cpp.pc.in > "$stage/lib/pkgconfig/sawabona-sdk-cpp.pc"
install -m 0644 "$csdk/packaging/SawabonaSdkConfig.cmake" "$stage/lib/cmake/SawabonaSdk/"
sed -e "s|@VERSION@|$c_version|g" "$csdk/packaging/SawabonaSdkConfigVersion.cmake.in" \
    > "$stage/lib/cmake/SawabonaSdk/SawabonaSdkConfigVersion.cmake"
install -m 0644 packaging/SawabonaSdkCppConfig.cmake "$stage/lib/cmake/SawabonaSdkCpp/"
sed -e "s|@VERSION@|$version|g" packaging/SawabonaSdkCppConfigVersion.cmake.in \
    > "$stage/lib/cmake/SawabonaSdkCpp/SawabonaSdkCppConfigVersion.cmake"

install -m 0644 examples/sawabona_smoke.cpp examples/CMakeLists.txt "$stage/examples/"
install -m 0644 LICENSE NOTICE README.md "$stage/"
install -m 0644 "docs/RELEASE-NOTES-$version.md" "$stage/RELEASE-NOTES.md"
{
  echo "sawabona-sdk-cpp $version $target"
  echo "commit $(git rev-parse HEAD 2>/dev/null || echo unknown)"
  echo "sawabona-sdk-c $c_version commit $(git -C "$csdk" rev-parse HEAD 2>/dev/null || echo unknown)"
  echo "sawabona-proof-ffi $ffi_version (release sawabona-proof-ffi-v$ffi_version)"
} > "$stage/BUILD-INFO"
find "$stage" -type f ! -name "$dylib" -exec chmod 0644 {} +

epoch="${SOURCE_DATE_EPOCH:-$(git log -1 --format=%ct 2>/dev/null || date +%s)}"
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime="@$epoch" \
    --format=gnu -C dist/stage -cf - "$name" | gzip -9n > "dist/$name.tar.gz"
rm -rf dist/stage
echo "dist/$name.tar.gz"
tar -tzvf "dist/$name.tar.gz"
