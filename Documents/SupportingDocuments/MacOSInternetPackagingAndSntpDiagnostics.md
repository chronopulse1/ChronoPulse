# macOS Internet Packaging and SNTP Diagnostics

## Scope

ChronoPulse is distributed directly and is not App-Sandboxed. Public Internet
SNTP traffic through `QUdpSocket` therefore does not require the App Sandbox
`com.apple.security.network.client` entitlement. The application continues to
carry `com.apple.security.device.audio-input` because calibration and normal
operation open the selected sound input.

## Bundle metadata

`Packaging/macOS/ChronoPulseInfo.plist.in` is the single CMake bundle template.
It supplies the executable name, stable bundle identifier, application name,
package type, icon, version fields, high-resolution support, and microphone
usage explanation. CMake owns bundle generation; no post-build signing command
remains in `CMakeLists.txt`.

## Signing ownership

`Packaging/macOS/build_macos_ifw_installer.sh` is the only signing path. It runs
`macdeployqt` first, signs nested code, applies the audio-input entitlement to
the main executable, seals the outer app bundle, and performs strict signature
verification. This avoids signing an incomplete bundle during an ordinary
CMake build and then invalidating that signature when Qt frameworks are added.

## Package verification

`Packaging/macOS/verify_macos_app_bundle.sh` runs after deployment/signing and
again after the app is copied into the Qt IFW payload. It verifies:

1. Required Info.plist keys and expected values.
2. The deployed icon declared by the plist.
3. Presence of `QtNetwork.framework` and the executable's link to it.
4. A valid deep code signature.
5. The audio-input entitlement on the executable.
6. Absence of an enabled App Sandbox entitlement.

The package build fails immediately if a check does not pass.

## Qt Installer Framework component metadata

The signed maintenance-tool payload is a hidden `Virtual` component with
`ForcedInstallation` enabled. It intentionally has no `Default` element. Qt
Installer Framework does not permit a component to be both virtual and
default-selected. The macOS packaging script validates this rule before it
runs `binarycreator` or `repogen`, so an invalid template fails early with the
name of the offending `package.xml`.

## SNTP failure categories

`SntpClient` now reports transport failures by stage:

- DNS lookup failure.
- UDP send failure.
- Reply timeout after a successful send.
- A final all-server summary with failure counts and targeted advice.

Protocol-level reply rejection, such as invalid NTP status, malformed
timestamps, or excessive round-trip time, remains separate from transport
failure. These messages make it possible to distinguish missing DNS/Internet
access, local socket failure, blocked UDP port 123, and an invalid server reply.
