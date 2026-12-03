#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SOURCE_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"

QT_ROOT="${QT_ROOT:-}"
IFW_ROOT="${QT_IFW_ROOT:-}"
REPOSITORY_URL="${CHRONOPULSE_UPDATE_REPOSITORY_URL:-}"
SIGN_IDENTITY="${CHRONOPULSE_APP_SIGN_IDENTITY:-}"
NOTARY_PROFILE="${CHRONOPULSE_NOTARY_PROFILE:-}"
OSX_ARCHITECTURES="${CHRONOPULSE_OSX_ARCHITECTURES:-}"
DEPLOYMENT_TARGET="${CHRONOPULSE_MACOS_DEPLOYMENT_TARGET:-}"
CLEAN=0

usage()
{
    cat <<'USAGE'
Build a ChronoPulse macOS Qt Installer Framework installer.

Usage:
  ./BuildMacOSPackage.sh [options]

Options:
  --qt-root PATH          Qt macOS kit, for example ~/Qt/6.11.1/macos
  --ifw-root PATH         Qt Installer Framework root or bin directory
  --repository-url URL    Hosted Qt IFW repository used for future updates
  --sign-identity NAME    Developer ID Application signing identity
  --notary-profile NAME   notarytool keychain profile; also notarizes the DMG
  --architectures LIST    CMake architecture list, e.g. arm64 or x86_64
  --deployment-target N   CMAKE_OSX_DEPLOYMENT_TARGET, e.g. 13.0
  --clean                 Remove the local build/staging workspace first
  -h, --help              Show this help

Equivalent environment variables:
  QT_ROOT, QT_IFW_ROOT, CHRONOPULSE_UPDATE_REPOSITORY_URL,
  CHRONOPULSE_APP_SIGN_IDENTITY, CHRONOPULSE_NOTARY_PROFILE,
  CHRONOPULSE_OSX_ARCHITECTURES, CHRONOPULSE_MACOS_DEPLOYMENT_TARGET
USAGE
}

while (($#)); do
    case "$1" in
        --qt-root)
            QT_ROOT="${2:?Missing value for --qt-root}"
            shift 2
            ;;
        --ifw-root)
            IFW_ROOT="${2:?Missing value for --ifw-root}"
            shift 2
            ;;
        --repository-url)
            REPOSITORY_URL="${2:?Missing value for --repository-url}"
            shift 2
            ;;
        --sign-identity)
            SIGN_IDENTITY="${2:?Missing value for --sign-identity}"
            shift 2
            ;;
        --notary-profile)
            NOTARY_PROFILE="${2:?Missing value for --notary-profile}"
            shift 2
            ;;
        --architectures)
            OSX_ARCHITECTURES="${2:?Missing value for --architectures}"
            shift 2
            ;;
        --deployment-target)
            DEPLOYMENT_TARGET="${2:?Missing value for --deployment-target}"
            shift 2
            ;;
        --clean)
            CLEAN=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "Unknown option: $1" >&2
            usage >&2
            exit 2
            ;;
    esac
done

step()
{
    printf '\n==> %s\n' "$1"
}

fail()
{
    echo "ERROR: $*" >&2
    exit 1
}

require_file()
{
    [[ -f "$1" ]] || fail "$2 was not found: $1"
}

require_dir()
{
    [[ -d "$1" ]] || fail "$2 was not found: $1"
}

find_command()
{
    command -v "$1" 2>/dev/null || true
}

numeric_version_key()
{
    local version="$1"
    local major=0 minor=0 patch=0
    IFS=. read -r major minor patch _ <<<"$version"
    printf '%04d%04d%04d' "${major:-0}" "${minor:-0}" "${patch:-0}"
}

find_qt_root()
{
    if [[ -n "$QT_ROOT" ]]; then
        printf '%s\n' "$QT_ROOT"
        return
    fi

    local qmake
    qmake="$(find_command qmake6)"
    [[ -n "$qmake" ]] || qmake="$(find_command qmake)"
    if [[ -n "$qmake" ]]; then
        "$qmake" -query QT_INSTALL_PREFIX
        return
    fi

    local best="" best_key="" candidate version key
    for candidate in "$HOME"/Qt/*/macos /Users/Shared/Qt/*/macos; do
        [[ -x "$candidate/bin/macdeployqt" ]] || continue
        version="$(basename "$(dirname "$candidate")")"
        key="$(numeric_version_key "$version")"
        if [[ -z "$best_key" || "$key" > "$best_key" ]]; then
            best="$candidate"
            best_key="$key"
        fi
    done

    [[ -n "$best" ]] || fail "No Qt macOS kit was found. Pass --qt-root, for example ~/Qt/6.11.1/macos."
    printf '%s\n' "$best"
}

find_ifw_bin()
{
    local requested="$1"
    if [[ -n "$requested" ]]; then
        if [[ -x "$requested/binarycreator" ]]; then
            printf '%s\n' "$requested"
            return
        fi
        if [[ -x "$requested/bin/binarycreator" ]]; then
            printf '%s\n' "$requested/bin"
            return
        fi
        fail "binarycreator was not found below --ifw-root $requested"
    fi

    local path_tool
    path_tool="$(find_command binarycreator)"
    if [[ -n "$path_tool" ]]; then
        dirname "$path_tool"
        return
    fi

    local best="" best_key="" candidate version key
    for candidate in "$HOME"/Qt/Tools/QtInstallerFramework/*/bin /Users/Shared/Qt/Tools/QtInstallerFramework/*/bin; do
        [[ -x "$candidate/binarycreator" ]] || continue
        version="$(basename "$(dirname "$candidate")")"
        key="$(numeric_version_key "$version")"
        if [[ -z "$best_key" || "$key" > "$best_key" ]]; then
            best="$candidate"
            best_key="$key"
        fi
    done

    [[ -n "$best" ]] || fail "Qt Installer Framework was not found. Install it with the Qt Maintenance Tool or pass --ifw-root."
    printf '%s\n' "$best"
}

find_cmake()
{
    local tool
    tool="$(find_command cmake)"
    if [[ -n "$tool" ]]; then
        printf '%s\n' "$tool"
        return
    fi
    for tool in \
        "$HOME/Qt/Tools/CMake/CMake.app/Contents/bin/cmake" \
        "$HOME/Qt/Tools/CMake/bin/cmake" \
        "/Users/Shared/Qt/Tools/CMake/CMake.app/Contents/bin/cmake"; do
        [[ -x "$tool" ]] && { printf '%s\n' "$tool"; return; }
    done
    fail "CMake was not found. Install CMake with the Qt Maintenance Tool or add it to PATH."
}

find_ninja()
{
    local tool
    tool="$(find_command ninja)"
    if [[ -n "$tool" ]]; then
        printf '%s\n' "$tool"
        return
    fi
    for tool in "$HOME/Qt/Tools/Ninja/ninja" "/Users/Shared/Qt/Tools/Ninja/ninja"; do
        [[ -x "$tool" ]] && { printf '%s\n' "$tool"; return; }
    done
    fail "Ninja was not found. Install Ninja with the Qt Maintenance Tool or add it to PATH."
}

render_config()
{
    local template="$1" output="$2" version="$3" repository_url="$4" component_version="$5"
    : >"$output"
    while IFS= read -r line || [[ -n "$line" ]]; do
        if [[ "$line" == *"@REMOTE_REPOSITORY_BLOCK@"* ]]; then
            if [[ -n "$repository_url" ]]; then
                cat >>"$output" <<EOF_REPOSITORY
    <RemoteRepositories>
        <Repository>
            <Url>${repository_url}</Url>
            <Enabled>1</Enabled>
            <DisplayName>ChronoPulse Updates</DisplayName>
        </Repository>
    </RemoteRepositories>
EOF_REPOSITORY
            fi
        else
            line="${line//@CHRONOPULSE_VERSION@/$version}"
            line="${line//@IFW_COMPONENT_VERSION@/$component_version}"
            printf '%s\n' "$line" >>"$output"
        fi
    done <"$template"
}

render_package_xml()
{
    local template="$1" output="$2" version="$3" release_date="$4" component_version="$5"
    local line
    : >"$output"
    while IFS= read -r line || [[ -n "$line" ]]; do
        line="${line//@CHRONOPULSE_VERSION@/$version}"
        line="${line//@IFW_COMPONENT_VERSION@/$component_version}"
        line="${line//@RELEASE_DATE@/$release_date}"
        printf '%s\n' "$line" >>"$output"
    done <"$template"
}

verify_ifw_package_xml()
{
    local package_xml="$1"
    local default_count forced_count virtual_value

    require_file "$package_xml" "Qt IFW package metadata"
    xmllint --noout "$package_xml"

    # Treat the presence of Default as incompatible with Virtual, regardless
    # of the textual Default value. Qt IFW validates these as mutually
    # exclusive metadata elements, not merely as mutually exclusive true
    # values. ForcedInstallation is also forbidden for virtual components:
    # some IFW releases normalize it into default-selection state and report
    # the same otherwise-confusing Default/Virtual exception.
    default_count="$(xmllint --xpath 'count(/Package/Default)' \
        "$package_xml" 2>/dev/null)"
    forced_count="$(xmllint --xpath 'count(/Package/ForcedInstallation)' \
        "$package_xml" 2>/dev/null)"
    virtual_value="$(xmllint --xpath 'normalize-space(string(/Package/Virtual))' \
        "$package_xml" 2>/dev/null | tr '[:upper:]' '[:lower:]')"

    if [[ "$virtual_value" == "true" && "$default_count" != "0" ]]; then
        fail "Invalid Qt IFW metadata in $package_xml: <Default> and <Virtual> are mutually exclusive."
    fi

    if [[ "$virtual_value" == "true" && "$forced_count" != "0" ]]; then
        fail "Invalid Qt IFW metadata in $package_xml: do not combine <ForcedInstallation> with <Virtual>; use AutoDependOn or Dependencies instead."
    fi
}

verify_maintenance_component_xml()
{
    local package_xml="$1"
    local auto_depend_on checkable

    verify_ifw_package_xml "$package_xml"

    auto_depend_on="$(xmllint --xpath \
        'normalize-space(string(/Package/AutoDependOn))' \
        "$package_xml" 2>/dev/null)"
    checkable="$(xmllint --xpath \
        'normalize-space(string(/Package/Checkable))' \
        "$package_xml" 2>/dev/null | tr '[:upper:]' '[:lower:]')"

    [[ "$auto_depend_on" == "com.chronopulse.app" ]] || \
        fail "Maintenance component must AutoDependOn com.chronopulse.app."
    [[ "$checkable" == "false" ]] || \
        fail "Maintenance component must use <Checkable>false</Checkable>."

    # These checks make the generated package immune to the IFW
    # Default/Virtual conflict before repogen or binarycreator is started.
    [[ "$(xmllint --xpath 'count(/Package/Default)' "$package_xml")" == "0" ]] || \
        fail "Maintenance component must not contain <Default>."
    [[ "$(xmllint --xpath 'count(/Package/Virtual)' "$package_xml")" == "0" ]] || \
        fail "Maintenance component must not contain <Virtual>."
    [[ "$(xmllint --xpath 'count(/Package/ForcedInstallation)' "$package_xml")" == "0" ]] || \
        fail "Maintenance component must not contain <ForcedInstallation>."
}

strip_finder_detritus()
{
    # Remove Finder metadata before signing. Extended attributes such as
    # com.apple.FinderInfo and resource forks are attached routinely by
    # Finder and by iCloud-synced locations (Desktop, Documents), and
    # codesign rejects any bundle carrying them:
    #   "resource fork, Finder information, or similar detritus not allowed"
    # Protected attributes that cannot be removed (com.apple.provenance)
    # do not affect codesign, so removal failures are ignored.
    local path="$1"
    /usr/bin/xattr -rc "$path" 2>/dev/null || true
    if [[ -d "$path" ]]; then
        /usr/bin/find "$path" -name .DS_Store -delete 2>/dev/null || true
        /usr/bin/dot_clean -m "$path" 2>/dev/null || true
    fi
}

sign_chronopulse_app()
{
    local app="$1" identity="$2" entitlements="$3"
    local executable="$app/Contents/MacOS/ChronoPulse"
    require_file "$executable" "ChronoPulse bundle executable"

    strip_finder_detritus "$app"

    if [[ -z "$identity" ]]; then
        # Sign nested Qt code first, then apply the microphone entitlement to
        # the main executable and finally seal the outer bundle. Re-signing in
        # this order avoids invalidating the bundle after the executable is
        # updated with its entitlement.
        codesign --force --deep --sign - "$app"
        codesign --force --entitlements "$entitlements" \
            --sign - "$executable"
        codesign --force --entitlements "$entitlements" \
            --sign - "$app"
    else
        codesign --force --options runtime --timestamp \
            --entitlements "$entitlements" --sign "$identity" "$executable"
        codesign --force --options runtime --timestamp \
            --entitlements "$entitlements" --sign "$identity" "$app"
    fi

    codesign --verify --deep --strict --verbose=2 "$app"
}

sign_installer_app()
{
    local app="$1" identity="$2"
    strip_finder_detritus "$app"
    if [[ -z "$identity" ]]; then
        codesign --force --deep --sign - "$app"
    else
        codesign --force --deep --options runtime --timestamp \
            --sign "$identity" "$app"
    fi
    codesign --verify --deep --strict --verbose=2 "$app"
}

sign_helper_executable()
{
    local executable="$1" identity="$2"
    strip_finder_detritus "$executable"
    if [[ -z "$identity" ]]; then
        codesign --force --sign - "$executable"
    else
        codesign --force --options runtime --timestamp \
            --sign "$identity" "$executable"
    fi
    codesign --verify --strict --verbose=2 "$executable"
}

[[ "$(uname -s)" == "Darwin" ]] || fail "The macOS installer must be built on macOS."

VERSION_FILE="$SOURCE_ROOT/ChronoPulseVersion"
require_file "$VERSION_FILE" "ChronoPulseVersion"
CHRONOPULSE_VERSION="$(tr -d '[:space:]' <"$VERSION_FILE")"
[[ "$CHRONOPULSE_VERSION" =~ ^([0-9]+\.[0-9]+(\.[0-9]+)?(\.[0-9]+)?)([A-Za-z][A-Za-z0-9]*)?$ ]] || fail "Invalid ChronoPulseVersion: $CHRONOPULSE_VERSION"
CHRONOPULSE_NUMERIC_VERSION="${BASH_REMATCH[1]}"
IFW_COMPONENT_VERSION="$CHRONOPULSE_NUMERIC_VERSION"
if [[ "$IFW_COMPONENT_VERSION" != *.*.* ]]; then
    IFW_COMPONENT_VERSION="${IFW_COMPONENT_VERSION}.0"
fi
RELEASE_DATE="$(date +%Y-%m-%d)"

QT_ROOT="$(find_qt_root)"
IFW_BIN="$(find_ifw_bin "$IFW_ROOT")"
CMAKE="$(find_cmake)"
CTEST="$(dirname "$CMAKE")/ctest"
NINJA="$(find_ninja)"
MACDEPLOYQT="$QT_ROOT/bin/macdeployqt"
BINARYCREATOR="$IFW_BIN/binarycreator"
REPOGEN="$IFW_BIN/repogen"
MAINTENANCE_TOOL_UPDATER="$IFW_BIN/maintenanceToolUpdater"

require_file "$CTEST" "ctest"
require_file "$MACDEPLOYQT" "macdeployqt"
require_file "$BINARYCREATOR" "binarycreator"
require_file "$REPOGEN" "repogen"
require_file "$MAINTENANCE_TOOL_UPDATER" "maintenanceToolUpdater"
require_file "$SCRIPT_DIR/ChronoPulse.entitlements" "ChronoPulse entitlements"
require_file "$SCRIPT_DIR/verify_macos_app_bundle.sh" "macOS application verifier"
require_file "$SOURCE_ROOT/Icons/macos/ChronoPulse_AppIcon.icns" "macOS application icon"
require_file "$SOURCE_ROOT/Icons/ChronoPulse_master_256x256_transparent.png" "installer logo"
require_file "$SOURCE_ROOT/ChronoPulseLicenseAgreement.txt" "license agreement"

if [[ -n "$NOTARY_PROFILE" && -z "$SIGN_IDENTITY" ]]; then
    fail "--notary-profile requires --sign-identity."
fi

SOURCE_ID="$(printf '%s' "$SOURCE_ROOT" | shasum -a 256 | awk '{print substr($1,1,12)}')"
WORK_ROOT="${CHRONOPULSE_BUILD_ROOT:-$HOME/Library/Caches/ChronoPulseBuild}"
PROJECT_WORK="$WORK_ROOT/$SOURCE_ID"
BUILD_DIR="$PROJECT_WORK/build-macos-release"
STAGE_DIR="$PROJECT_WORK/ifw-macos"
OUTPUT_DIR="$SOURCE_ROOT/Output/Installers/macOS"
REPOSITORY_DIR="$SOURCE_ROOT/Output/Repositories/macOS"

if ((CLEAN)); then
    step "Cleaning macOS build workspace"
    rm -rf "$PROJECT_WORK"
fi

mkdir -p "$BUILD_DIR" "$STAGE_DIR" "$OUTPUT_DIR" "$REPOSITORY_DIR"
rm -rf "$STAGE_DIR"/*

step "Configuring ChronoPulse $CHRONOPULSE_VERSION"
printf 'Qt:  %s\nIFW: %s\n' "$QT_ROOT" "$IFW_BIN"

CMAKE_ARGS=(
    -S "$SOURCE_ROOT"
    -B "$BUILD_DIR"
    -G Ninja
    -DCMAKE_BUILD_TYPE=Release
    -DBUILD_TESTING=ON
    -DCMAKE_PREFIX_PATH="$QT_ROOT"
    -DCMAKE_MAKE_PROGRAM="$NINJA"
)
[[ -n "$OSX_ARCHITECTURES" ]] && CMAKE_ARGS+=("-DCMAKE_OSX_ARCHITECTURES=$OSX_ARCHITECTURES")
[[ -n "$DEPLOYMENT_TARGET" ]] && CMAKE_ARGS+=("-DCMAKE_OSX_DEPLOYMENT_TARGET=$DEPLOYMENT_TARGET")
"$CMAKE" "${CMAKE_ARGS[@]}"

step "Building ChronoPulse.app and calibration numerical tests"
"$CMAKE" --build "$BUILD_DIR" --config Release --parallel

step "Running deterministic calibration numerical tests"
"$CTEST" --test-dir "$BUILD_DIR" -C Release --output-on-failure

BUILT_APP="$BUILD_DIR/ChronoPulse.app"
require_dir "$BUILT_APP" "ChronoPulse.app"

DEPLOYED_APP="$STAGE_DIR/deployed/ChronoPulse.app"
mkdir -p "$(dirname "$DEPLOYED_APP")"
rm -rf "$DEPLOYED_APP"
ditto "$BUILT_APP" "$DEPLOYED_APP"

step "Deploying Qt frameworks and plugins"
if [[ -n "$SIGN_IDENTITY" ]]; then
    "$MACDEPLOYQT" "$DEPLOYED_APP" -always-overwrite -verbose=2 \
        "-sign-for-notarization=$SIGN_IDENTITY"
else
    "$MACDEPLOYQT" "$DEPLOYED_APP" -always-overwrite -verbose=2 -no-codesign
fi

step "Signing deployed ChronoPulse.app"
sign_chronopulse_app "$DEPLOYED_APP" "$SIGN_IDENTITY" "$SCRIPT_DIR/ChronoPulse.entitlements"

step "Verifying deployed ChronoPulse.app"
bash "$SCRIPT_DIR/verify_macos_app_bundle.sh" \
    "$DEPLOYED_APP" \
    "$CHRONOPULSE_NUMERIC_VERSION" \
    "com.chronopulse.app"

APP_EXECUTABLE="$DEPLOYED_APP/Contents/MacOS/ChronoPulse"
ARCHS="$(lipo -archs "$APP_EXECUTABLE" 2>/dev/null || uname -m)"
case "$ARCHS" in
    *arm64*x86_64*|*x86_64*arm64*) ARCH_LABEL="universal2" ;;
    *arm64*) ARCH_LABEL="arm64" ;;
    *x86_64*) ARCH_LABEL="x86_64" ;;
    *) ARCH_LABEL="$(uname -m)" ;;
esac

IFW_ROOT_STAGE="$STAGE_DIR/installer"
CONFIG_DIR="$IFW_ROOT_STAGE/config"
PACKAGES_DIR="$IFW_ROOT_STAGE/packages"
COMPONENT_DIR="$PACKAGES_DIR/com.chronopulse.app"
META_DIR="$COMPONENT_DIR/meta"
DATA_DIR="$COMPONENT_DIR/data"
MAINTENANCE_COMPONENT_DIR="$PACKAGES_DIR/qt.tools.maintenance"
MAINTENANCE_META_DIR="$MAINTENANCE_COMPONENT_DIR/meta"
MAINTENANCE_DATA_DIR="$MAINTENANCE_COMPONENT_DIR/data"
mkdir -p "$CONFIG_DIR" "$META_DIR" "$DATA_DIR" \
    "$MAINTENANCE_META_DIR" "$MAINTENANCE_DATA_DIR"

step "Preparing Qt Installer Framework package"
render_config \
    "$SCRIPT_DIR/IFW/config/config.xml.in" \
    "$CONFIG_DIR/config.xml" \
    "$CHRONOPULSE_VERSION" \
    "$REPOSITORY_URL" \
    "$IFW_COMPONENT_VERSION"
cp "$SCRIPT_DIR/IFW/config/controller.qs" "$CONFIG_DIR/controller.qs"
cp "$SOURCE_ROOT/Icons/macos/ChronoPulse_AppIcon.icns" "$CONFIG_DIR/ChronoPulse_AppIcon.icns"
cp "$SOURCE_ROOT/Icons/ChronoPulse_master_256x256_transparent.png" "$CONFIG_DIR/chronopulse-logo.png"

render_package_xml \
    "$SCRIPT_DIR/IFW/packages/com.chronopulse.app/meta/package.xml.in" \
    "$META_DIR/package.xml" \
    "$CHRONOPULSE_VERSION" \
    "$RELEASE_DATE" \
    "$IFW_COMPONENT_VERSION"
cp "$SCRIPT_DIR/IFW/packages/com.chronopulse.app/meta/installscript.qs" "$META_DIR/installscript.qs"
cp "$SOURCE_ROOT/ChronoPulseLicenseAgreement.txt" "$META_DIR/ChronoPulseLicenseAgreement.txt"
ditto "$DEPLOYED_APP" "$DATA_DIR/ChronoPulse.app"

step "Verifying installer payload application"
bash "$SCRIPT_DIR/verify_macos_app_bundle.sh" \
    "$DATA_DIR/ChronoPulse.app" \
    "$CHRONOPULSE_NUMERIC_VERSION" \
    "com.chronopulse.app"

render_package_xml \
    "$SCRIPT_DIR/IFW/packages/qt.tools.maintenance/meta/package.xml.in" \
    "$MAINTENANCE_META_DIR/package.xml" \
    "$CHRONOPULSE_VERSION" \
    "$RELEASE_DATE" \
    "$IFW_COMPONENT_VERSION"
cp "$SCRIPT_DIR/IFW/packages/qt.tools.maintenance/meta/installscript.qs" \
    "$MAINTENANCE_META_DIR/installscript.qs"

step "Validating Qt Installer Framework package metadata"
verify_ifw_package_xml "$META_DIR/package.xml"
verify_maintenance_component_xml "$MAINTENANCE_META_DIR/package.xml"

step "Creating signed macOS Maintenance Tool component"
MAINTENANCE_BUILD_DIR="$STAGE_DIR/maintenance-tool"
rm -rf "$MAINTENANCE_BUILD_DIR"
mkdir -p "$MAINTENANCE_BUILD_DIR"
(
    cd "$MAINTENANCE_BUILD_DIR"
    "$BINARYCREATOR" -c "$CONFIG_DIR/config.xml" --mt
)
GENERATED_MAINTENANCE_APP="$MAINTENANCE_BUILD_DIR/ChronoPulseMaintenanceTool.app"
require_dir "$GENERATED_MAINTENANCE_APP" "generated ChronoPulse Maintenance Tool"
sign_installer_app "$GENERATED_MAINTENANCE_APP" "$SIGN_IDENTITY"
ditto "$GENERATED_MAINTENANCE_APP" \
    "$MAINTENANCE_DATA_DIR/ChronoPulseMaintenanceTool.app"
cp "$MAINTENANCE_TOOL_UPDATER" \
    "$MAINTENANCE_DATA_DIR/maintenanceToolUpdater"
chmod +x "$MAINTENANCE_DATA_DIR/maintenanceToolUpdater"
sign_helper_executable \
    "$MAINTENANCE_DATA_DIR/maintenanceToolUpdater" \
    "$SIGN_IDENTITY"

xmllint --noout "$CONFIG_DIR/config.xml"

step "Generating macOS update repository"
ARCH_REPOSITORY="$REPOSITORY_DIR/$ARCH_LABEL"
rm -rf "$ARCH_REPOSITORY"
"$REPOGEN" -p "$PACKAGES_DIR" "$ARCH_REPOSITORY"

INSTALLER_BASENAME="ChronoPulse-Setup-${CHRONOPULSE_VERSION}-macOS-${ARCH_LABEL}"
INSTALLER_APP="$OUTPUT_DIR/${INSTALLER_BASENAME}.app"
INSTALLER_DMG="$OUTPUT_DIR/${INSTALLER_BASENAME}.dmg"
rm -rf "$INSTALLER_APP" "$INSTALLER_DMG"

step "Creating Qt IFW installer application"
# Assemble and sign the installer in a private temporary directory. iCloud
# Drive continuously re-stamps com.apple.FinderInfo onto items in synced
# folders (Desktop, Documents), so signing inside such a folder races the
# sync daemon and codesign intermittently fails with "resource fork, Finder
# information, or similar detritus not allowed". $TMPDIR is never synced.
INSTALLER_WORK_DIR="$(mktemp -d "${TMPDIR:-/tmp}/chronopulse-installer.XXXXXX")"
trap 'rm -rf "$INSTALLER_WORK_DIR"' EXIT
INSTALLER_WORK_APP="$INSTALLER_WORK_DIR/${INSTALLER_BASENAME}.app"
INSTALLER_WORK_DMG="$INSTALLER_WORK_DIR/${INSTALLER_BASENAME}.dmg"

BINARY_ARGS=( -c "$CONFIG_DIR/config.xml" -p "$PACKAGES_DIR" )
if [[ -n "$REPOSITORY_URL" ]]; then
    BINARY_ARGS+=( --hybrid )
else
    BINARY_ARGS+=( --offline-only )
fi
"$BINARYCREATOR" "${BINARY_ARGS[@]}" "$INSTALLER_WORK_APP"
require_dir "$INSTALLER_WORK_APP" "Qt IFW installer app"

step "Signing installer application"
sign_installer_app "$INSTALLER_WORK_APP" "$SIGN_IDENTITY"

step "Creating distributable DMG"
hdiutil create \
    -volname "ChronoPulse Installer" \
    -srcfolder "$INSTALLER_WORK_APP" \
    -format UDZO \
    -ov \
    "$INSTALLER_WORK_DMG"

if [[ -n "$SIGN_IDENTITY" ]]; then
    strip_finder_detritus "$INSTALLER_WORK_DMG"
    codesign --force --timestamp --sign "$SIGN_IDENTITY" "$INSTALLER_WORK_DMG"
    codesign --verify --verbose=2 "$INSTALLER_WORK_DMG"
fi

if [[ -n "$NOTARY_PROFILE" ]]; then
    step "Notarizing and stapling installer DMG"
    xcrun notarytool submit "$INSTALLER_WORK_DMG" \
        --keychain-profile "$NOTARY_PROFILE" --wait
    xcrun stapler staple "$INSTALLER_WORK_DMG"
    xcrun stapler validate "$INSTALLER_WORK_DMG"
    spctl --assess --type open --context context:primary-signature --verbose=2 "$INSTALLER_WORK_DMG"
fi

step "Publishing installer artifacts"
# Everything is fully signed, stapled, and sealed inside the DMG before it is
# copied into the (possibly iCloud-synced) output folder. Any xattrs the sync
# daemon adds to the DMG file afterwards do not affect its embedded signature
# or the app inside it. The standalone .app is also published for local
# testing; install from the DMG when verifying Gatekeeper behavior.
ditto "$INSTALLER_WORK_DMG" "$INSTALLER_DMG"
ditto "$INSTALLER_WORK_APP" "$INSTALLER_APP"
rm -rf "$INSTALLER_WORK_DIR"
trap - EXIT

( cd "$OUTPUT_DIR" && shasum -a 256 "$(basename "$INSTALLER_DMG")" >"$(basename "$INSTALLER_DMG").sha256" )

step "macOS installer complete"
printf 'Installer:  %s\n' "$INSTALLER_DMG"
printf 'Checksum:   %s\n' "$INSTALLER_DMG.sha256"
printf 'Repository: %s\n' "$ARCH_REPOSITORY"
if [[ -z "$REPOSITORY_URL" ]]; then
    printf '\nNo remote repository URL was supplied. The installer works offline, but\n'
    printf 'the installed Maintenance Tool will not discover online updates until a\n'
    printf 'repository URL is configured in a future installer build.\n'
fi
