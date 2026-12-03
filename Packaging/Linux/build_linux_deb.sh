#!/usr/bin/env bash
# Build a self-contained ChronoPulse Debian package for a supported Linux
# target. Target-specific wrappers call this script so the deployment and
# validation logic remains in one place.
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
SOURCE_DIR="$(cd -- "${SCRIPT_DIR}/../.." && pwd)"

usage() {
    cat <<'USAGE'
Build a self-contained ChronoPulse Debian installer.

Usage:
  ./Packaging/Linux/build_linux_deb.sh --target TARGET [--clean]

Targets:
  raspberry-pi   Raspberry Pi OS on the current ARM architecture
  ubuntu-amd64   64-bit Ubuntu for Intel and AMD x86-64 processors

Options:
  --clean        Remove the target's previous package build directory first
  -h, --help     Show this help

Environment:
  QT_ROOT        Optional Qt target-kit directory. Examples:
                   $HOME/Qt/6.11.1/gcc_arm64
                   $HOME/Qt/6.11.1/gcc_64
  ALLOW_NON_UBUNTU=1
                 Permit the ubuntu-amd64 target to be built on a non-Ubuntu
                 Debian-compatible system. This is not recommended for a
                 distributable Ubuntu package.
USAGE
}

TARGET=""
CLEAN_BUILD=0
while (($#)); do
    case "$1" in
        --target)
            shift
            if (($# == 0)); then
                echo "--target requires a value." >&2
                usage >&2
                exit 2
            fi
            TARGET="$1"
            ;;
        --clean)
            CLEAN_BUILD=1
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            printf 'Unknown argument: %s\n\n' "$1" >&2
            usage >&2
            exit 2
            ;;
    esac
    shift
done

if [[ -z "${TARGET}" ]]; then
    echo "A target is required." >&2
    usage >&2
    exit 2
fi

if [[ "$(uname -s)" != "Linux" ]]; then
    echo "The Linux package creator must be run on Linux." >&2
    exit 1
fi

case "${TARGET}" in
    raspberry-pi)
        TARGET_DESCRIPTION="Raspberry Pi OS"
        BUILD_DIR="${SOURCE_DIR}/build-rpi-deb"
        OUTPUT_DIR="${SOURCE_DIR}/Output/Installers/RaspberryPi"
        QT_KIT_GLOB="gcc_arm64"
        QT_ROOT_EXAMPLE='${HOME}/Qt/6.11.1/gcc_arm64'
        PACKAGE_FLAVOR="raspberrypi"
        PACKAGE_RELEASE="7"
        CPACK_LOG_NAME="cpack-rpi.log"
        ;;
    ubuntu-amd64)
        TARGET_DESCRIPTION="Ubuntu 64-bit (Intel/AMD x86-64)"
        BUILD_DIR="${SOURCE_DIR}/build-ubuntu-amd64-deb"
        OUTPUT_DIR="${SOURCE_DIR}/Output/Installers/Ubuntu-amd64"
        QT_KIT_GLOB="gcc_64"
        QT_ROOT_EXAMPLE='${HOME}/Qt/6.11.1/gcc_64'
        PACKAGE_FLAVOR="ubuntu-amd64"
        PACKAGE_RELEASE="1"
        CPACK_LOG_NAME="cpack-ubuntu-amd64.log"
        ;;
    *)
        echo "Unsupported target: ${TARGET}" >&2
        usage >&2
        exit 2
        ;;
esac

# Validate the host before selecting tools. Debian architecture names are used
# because they are also written into the generated package metadata.
ARCHITECTURE="$(dpkg --print-architecture 2>/dev/null || true)"
if [[ -z "${ARCHITECTURE}" ]]; then
    echo "dpkg is required to determine the package architecture." >&2
    exit 1
fi

case "${TARGET}" in
    raspberry-pi)
        case "${ARCHITECTURE}" in
            arm64|armhf) ;;
            *)
                echo "The Raspberry Pi target requires arm64 or armhf." >&2
                echo "dpkg reports: ${ARCHITECTURE}" >&2
                exit 1
                ;;
        esac
        ;;
    ubuntu-amd64)
        if [[ "${ARCHITECTURE}" != "amd64" || "$(uname -m)" != "x86_64" ]]; then
            echo "The Ubuntu amd64 package must be built on an x86-64/amd64 machine." >&2
            echo "uname -m: $(uname -m)" >&2
            echo "dpkg architecture: ${ARCHITECTURE}" >&2
            exit 1
        fi

        if [[ -r /etc/os-release ]]; then
            # shellcheck disable=SC1091
            . /etc/os-release
            if [[ "${ID:-}" != "ubuntu" && "${ALLOW_NON_UBUNTU:-0}" != "1" ]]; then
                echo "The ubuntu-amd64 target should be built on Ubuntu." >&2
                echo "This system reports ID='${ID:-unknown}'." >&2
                echo "Use ALLOW_NON_UBUNTU=1 only for deliberate testing." >&2
                exit 1
            fi
        fi
        ;;
esac

# Locate qt-cmake. Qt Online Installer kit names differ by architecture.
QT_CMAKE=""
if [[ -n "${QT_ROOT:-}" ]]; then
    QT_CMAKE="${QT_ROOT}/bin/qt-cmake"
elif command -v qt-cmake >/dev/null 2>&1; then
    QT_CMAKE="$(command -v qt-cmake)"
else
    shopt -s nullglob
    qt_candidates=("${HOME}"/Qt/*/"${QT_KIT_GLOB}"/bin/qt-cmake)
    shopt -u nullglob
    if ((${#qt_candidates[@]} > 0)); then
        IFS=$'\n' qt_candidates=($(printf '%s\n' "${qt_candidates[@]}" | sort -V))
        unset IFS
        QT_CMAKE="${qt_candidates[-1]}"
    fi
fi

if [[ -z "${QT_CMAKE}" || ! -x "${QT_CMAKE}" ]]; then
    cat >&2 <<EOF2
Could not find qt-cmake for ${TARGET_DESCRIPTION}.

Add the correct qt-cmake to PATH or set QT_ROOT, for example:
  export QT_ROOT="${QT_ROOT_EXAMPLE}"
EOF2
    exit 1
fi

QT_KIT_ROOT="$(cd -- "$(dirname -- "${QT_CMAKE}")/.." && pwd)"
QT_INSTALLER_ROOT="$(cd -- "${QT_KIT_ROOT}/../.." && pwd)"
QT_CMAKE_TOOLS_DIR="${QT_INSTALLER_ROOT}/Tools/CMake/bin"

# Prefer the CMake/CPack pair installed by the Qt Online Installer. Mixing
# CMake versions between configure and package stages caused prior deployment
# failures, so both commands are selected together.
if [[ -x "${QT_CMAKE_TOOLS_DIR}/cmake" && -x "${QT_CMAKE_TOOLS_DIR}/cpack" ]]; then
    CMAKE_BIN="${QT_CMAKE_TOOLS_DIR}/cmake"
    CPACK_BIN="${QT_CMAKE_TOOLS_DIR}/cpack"
    export PATH="${QT_CMAKE_TOOLS_DIR}:${PATH}"
else
    CMAKE_BIN="$(command -v cmake || true)"
    CPACK_BIN="$(command -v cpack || true)"
fi

for required_tool in dpkg dpkg-deb dpkg-shlibdeps objdump file sha256sum; do
    if ! command -v "${required_tool}" >/dev/null 2>&1; then
        echo "Missing required tool: ${required_tool}" >&2
        echo "Install the packaging prerequisites with:" >&2
        echo "  sudo apt install build-essential cmake ninja-build dpkg-dev binutils file libasound2-dev" >&2
        exit 1
    fi
done

if [[ -z "${CMAKE_BIN}" || ! -x "${CMAKE_BIN}" || -z "${CPACK_BIN}" || ! -x "${CPACK_BIN}" ]]; then
    echo "Could not find matching cmake and cpack executables." >&2
    exit 1
fi

CMAKE_VERSION="$(${CMAKE_BIN} --version | awk 'NR == 1 { print $3 }')"
if ! dpkg --compare-versions "${CMAKE_VERSION}" ge "3.22"; then
    echo "CMake ${CMAKE_VERSION} is too old; CMake 3.22 or newer is required." >&2
    exit 1
fi

if [[ ! -f /usr/include/alsa/asoundlib.h ]]; then
    echo "Missing ALSA development headers: /usr/include/alsa/asoundlib.h" >&2
    echo "Install them with: sudo apt install libasound2-dev" >&2
    exit 1
fi

# Broken links in a Qt kit make deployment fail with an unhelpful CMake
# 'file unknown error'. Report them before spending time compiling.
mapfile -t broken_qt_links < <(
    find "${QT_KIT_ROOT}/lib" "${QT_KIT_ROOT}/plugins" \
        -xtype l -print 2>/dev/null || true
)
if ((${#broken_qt_links[@]} > 0)); then
    echo "The selected Qt kit contains broken symbolic links:" >&2
    printf '  %s\n' "${broken_qt_links[@]}" >&2
    echo "Repair or reinstall the Qt kit before creating the package." >&2
    exit 1
fi

if ((CLEAN_BUILD)); then
    rm -rf -- "${BUILD_DIR}"
fi
mkdir -p -- "${BUILD_DIR}" "${OUTPUT_DIR}"

GENERATOR_ARGS=()
if command -v ninja >/dev/null 2>&1; then
    GENERATOR_ARGS=(-G Ninja)
fi

echo "Target:        ${TARGET_DESCRIPTION}"
echo "Qt CMake:     ${QT_CMAKE}"
echo "Qt kit:       ${QT_KIT_ROOT}"
echo "CMake:        ${CMAKE_BIN} (${CMAKE_VERSION})"
echo "CPack:        ${CPACK_BIN}"
echo "Architecture: ${ARCHITECTURE}"
echo "Build folder: ${BUILD_DIR}"

"${QT_CMAKE}" \
    -S "${SOURCE_DIR}" \
    -B "${BUILD_DIR}" \
    "${GENERATOR_ARGS[@]}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_TESTING=ON \
    -DCHRONOPULSE_LINUX_DEB=ON \
    -DCHRONOPULSE_LINUX_PACKAGE_FLAVOR="${PACKAGE_FLAVOR}" \
    -DCHRONOPULSE_DEB_RELEASE="${PACKAGE_RELEASE}"

"${CMAKE_BIN}" --build "${BUILD_DIR}" --parallel

CTEST_BIN="$(dirname "${CMAKE_BIN}")/ctest"
if [[ ! -x "${CTEST_BIN}" ]]; then
    CTEST_BIN="$(command -v ctest || true)"
fi
if [[ -z "${CTEST_BIN}" || ! -x "${CTEST_BIN}" ]]; then
    echo "ctest was not found; deterministic calibration tests cannot run." >&2
    exit 1
fi
echo "Running deterministic calibration numerical tests"
"${CTEST_BIN}" --test-dir "${BUILD_DIR}" --output-on-failure

DEPLOY_EXECUTABLE="${BUILD_DIR}/ChronoPulse"
if [[ ! -x "${DEPLOY_EXECUTABLE}" ]]; then
    echo "Expected ChronoPulse executable was not found:" >&2
    echo "  ${DEPLOY_EXECUTABLE}" >&2
    exit 1
fi

EXECUTABLE_DESCRIPTION="$(file -b "${DEPLOY_EXECUTABLE}")"
case "${TARGET}" in
    raspberry-pi)
        if [[ "${ARCHITECTURE}" == "arm64" && "${EXECUTABLE_DESCRIPTION}" != *"ARM aarch64"* ]]; then
            echo "The executable is not an ARM64 ELF file:" >&2
            echo "  ${EXECUTABLE_DESCRIPTION}" >&2
            exit 1
        fi
        if [[ "${ARCHITECTURE}" == "armhf" && "${EXECUTABLE_DESCRIPTION}" != *"ARM"* ]]; then
            echo "The executable is not an ARM ELF file:" >&2
            echo "  ${EXECUTABLE_DESCRIPTION}" >&2
            exit 1
        fi
        ;;
    ubuntu-amd64)
        if [[ "${EXECUTABLE_DESCRIPTION}" != *"ELF 64-bit"* || "${EXECUTABLE_DESCRIPTION}" != *"x86-64"* ]]; then
            echo "The executable is not a 64-bit x86-64 ELF file:" >&2
            echo "  ${EXECUTABLE_DESCRIPTION}" >&2
            exit 1
        fi
        ;;
esac

if ! objdump -p "${DEPLOY_EXECUTABLE}" >/dev/null 2>&1; then
    echo "objdump could not inspect the ChronoPulse executable." >&2
    exit 1
fi

DEPLOY_SCRIPT="${BUILD_DIR}/.qt/deploy_ChronoPulse_direct.cmake"
if [[ ! -f "${DEPLOY_SCRIPT}" ]]; then
    echo "The configured Qt deployment script was not generated:" >&2
    echo "  ${DEPLOY_SCRIPT}" >&2
    exit 1
fi

if ! grep -Fq -- "${DEPLOY_EXECUTABLE}" "${DEPLOY_SCRIPT}"; then
    echo "The Qt deployment script does not contain the executable path." >&2
    exit 1
fi

for required_layout in \
    'set(QT_DEPLOY_BIN_DIR "opt/chronopulse/bin")' \
    'set(QT_DEPLOY_LIB_DIR "opt/chronopulse/lib")' \
    'set(QT_DEPLOY_PLUGINS_DIR "opt/chronopulse/plugins")'; do
    if ! grep -Fq -- "${required_layout}" "${DEPLOY_SCRIPT}"; then
        echo "The Qt deployment script is missing this layout override:" >&2
        echo "  ${required_layout}" >&2
        exit 1
    fi
done

echo "Qt deploy script: ${DEPLOY_SCRIPT}"

rm -f -- "${BUILD_DIR}"/chronopulse_*.deb
rm -rf -- "${BUILD_DIR}/_CPack_Packages"
CPACK_LOG="${BUILD_DIR}/${CPACK_LOG_NAME}"
set +e
(
    cd -- "${BUILD_DIR}"
    "${CPACK_BIN}" --verbose -G DEB --config CPackConfig.cmake
) 2>&1 | tee "${CPACK_LOG}"
cpack_status=${PIPESTATUS[0]}
set -e

if ((cpack_status != 0)); then
    echo >&2
    echo "CPack failed. Full log: ${CPACK_LOG}" >&2
    exit "${cpack_status}"
fi

mapfile -t packages < <(find "${BUILD_DIR}" -maxdepth 1 -type f -name 'chronopulse_*.deb' -print)
if ((${#packages[@]} != 1)); then
    echo "Expected exactly one generated .deb package, found ${#packages[@]}." >&2
    exit 1
fi

package_path="${packages[0]}"
package_architecture="$(dpkg-deb --field "${package_path}" Architecture)"
if [[ "${package_architecture}" != "${ARCHITECTURE}" ]]; then
    echo "Package architecture mismatch." >&2
    echo "Expected: ${ARCHITECTURE}" >&2
    echo "Package:  ${package_architecture}" >&2
    exit 1
fi

# Validate the essential package layout before copying the artifact.
package_contents="$(dpkg-deb --contents "${package_path}")"
for required_path in \
    './opt/chronopulse/bin/ChronoPulse' \
    './opt/chronopulse/bin/qt.conf' \
    './usr/bin/chronopulse' \
    './usr/share/applications/chronopulse.desktop'; do
    if ! grep -Fq -- "${required_path}" <<<"${package_contents}"; then
        echo "Generated package is missing: ${required_path}" >&2
        exit 1
    fi
done

if ! grep -Eq '/opt/chronopulse/plugins/platforms/libq(xcb|wayland).*\.so' <<<"${package_contents}"; then
    echo "Generated package does not contain an expected Qt Linux platform plugin." >&2
    exit 1
fi
if ! grep -Fq '/opt/chronopulse/plugins/sqldrivers/libqsqlite.so' <<<"${package_contents}"; then
    echo "Generated package does not contain the Qt SQLite driver." >&2
    exit 1
fi

# ChronoPulse stores data only through SQLite. Optional Qt SQL drivers must not
# enter the package because dpkg-shlibdeps would then require database client
# libraries that ChronoPulse never uses.
if grep -Eq '/opt/chronopulse/plugins/sqldrivers/libqsql(ibase|mimer|oci|mysql|odbc|psql)\.so' \
        <<<"${package_contents}"; then
    echo "Generated package contains an unused Qt SQL driver." >&2
    echo "Only libqsqlite.so is permitted in the ChronoPulse package." >&2
    exit 1
fi

final_path="${OUTPUT_DIR}/$(basename -- "${package_path}")"
cp -f -- "${package_path}" "${final_path}"
sha256sum "${final_path}" > "${final_path}.sha256"

echo
echo "Installer created:"
echo "  ${final_path}"
echo "  ${final_path}.sha256"
echo
echo "Inspect it with:"
echo "  dpkg-deb --info \"${final_path}\""
echo "  dpkg-deb --contents \"${final_path}\""
echo
echo "Install or upgrade it with:"
echo "  sudo apt install \"${final_path}\""
