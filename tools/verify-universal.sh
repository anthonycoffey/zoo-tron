#!/usr/bin/env bash
#
# Verify the built macOS plugin bundles really are universal (arm64 + x86_64).
#
# CMAKE_OSX_ARCHITECTURES asks for both, but it is silently ignored if it is set
# after project() - see the comment at the top of CMakeLists.txt. That is how
# v0.1.0-rc1 and rc2 shipped arm64-only bundles described as universal: every
# job passed, because nothing looked at the binary. lipo settles it.
#
# Usage: tools/verify-universal.sh [build-dir]        (default: build)
#
# Lives in tools/ rather than inline in a workflow so release.yml and tests.yml
# check the same thing, and so it can be run by hand on a mac.
set -euo pipefail

build_dir="${1:-build}"
artefacts="${build_dir}/ZooTron_artefacts/Release"

status=0
checked=0

for bundle in "AU/Zoo-Tron III.component" "VST3/Zoo-Tron III.vst3"; do
    macos_dir="${artefacts}/${bundle}/Contents/MacOS"

    if [ ! -d "$macos_dir" ]; then
        echo "::error::bundle not found: ${bundle} (looked in ${macos_dir})"
        status=1
        continue
    fi

    bin="$(find "$macos_dir" -maxdepth 1 -type f | head -1)"
    if [ -z "$bin" ]; then
        echo "::error::no executable inside ${bundle}"
        status=1
        continue
    fi

    checked=$((checked + 1))
    archs="$(lipo -archs "$bin")"
    echo "${bundle} -> ${archs}"

    for want in arm64 x86_64; do
        case " ${archs} " in
            *" ${want} "*) ;;
            *)
                echo "::error::${bundle} has no ${want} slice (found: ${archs})"
                status=1
                ;;
        esac
    done
done

# A typo in a path above would otherwise look like a pass.
if [ "$checked" -eq 0 ]; then
    echo "::error::no plugin binaries were checked, so nothing was verified"
    status=1
fi

exit $status
