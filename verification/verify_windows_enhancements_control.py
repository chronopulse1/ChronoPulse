#!/usr/bin/env python3
"""Static invariants for Windows microphone-enhancements control."""

import re
from pathlib import Path


root = Path(__file__).resolve().parents[1]
api = (root / "WindowsAudioApi.cpp").read_text(encoding="utf-8")
controller = (root / "WindowsAudioQtController.cpp").read_text(encoding="utf-8")
main = (root / "MainWindow.cpp").read_text(encoding="utf-8")
main_header = (root / "MainWindow.h").read_text(encoding="utf-8")
ui = (root / "MainWindow.ui").read_text(encoding="utf-8")
microphone_header = (root / "MicrophoneControl.h").read_text(encoding="utf-8")
design = (
    root
    / "Documents"
    / "SupportingDocuments"
    / "WindowsAudioEnhancementsDesignAndBehavior.md"
).read_text(encoding="utf-8")
release_notes = (
    root
    / "Documents"
    / "SupportingDocuments"
    / "ChronoPulse_v12.0_Input_Device_Processing_State_Fix_ReleaseNotes.md"
).read_text(encoding="utf-8")

setter_start = api.index("WindowsAudioApi::setAudioEnhancementsStatus")
setter = api[setter_start:api.index("} // namespace WindowsAudio", setter_start)]
assert "setSysFxInFxStore" in setter
assert "setSysFxInEndpointStore" in setter
assert "SUCCEEDED(endpointHr) || SUCCEEDED(fxHr)" in setter

capability_start = api.index("WindowsAudioApi::hasAudioEnhancements")
capability_end = api.index(
    "WindowsAudioApi::getAudioEnhancementsDebugString", capability_start)
capability = api[capability_start:capability_end]
assert "LOCAL_AUDIO_FX_REGISTRATION_KEYS" in capability
assert "propVariantHasRegisteredValue" in capability
assert "getPropertyFromFxStore" in capability
assert "getSysFxFromFxStore" in capability
assert "getSysFxFromEndpointStore" in capability
assert "audioEnhancementsStatusFromPropVariant" in capability
assert "getPropertyFromEndpointStore" not in capability

# Windows may move the recognized master value out of the active Fx-store view
# when a named mode such as Voice Clarity is selected. Endpoint master state is
# valid capability evidence; endpoint-only APO registration fallback is not.
assert capability.index("getSysFxFromFxStore") < capability.index(
    "getSysFxFromEndpointStore")
assert capability.index("getSysFxFromEndpointStore") < capability.index(
    "LOCAL_AUDIO_FX_REGISTRATION_KEYS")

registration_value_start = api.index("static bool propVariantHasRegisteredValue")
registration_value_end = api.index(
    "static HRESULT getPropertyFromFxStore", registration_value_start)
registration_value = api[registration_value_start:registration_value_end]
assert "VT_LPWSTR" in registration_value
assert "VT_CLSID" in registration_value
assert "return false;" in registration_value

# The old timer/retry path could publish stale pre-restart readback and visibly
# reverse a successful selection. Keep the explicit selection authoritative for
# the current endpoint binding instead.
assert "enhancementsUserSelectionValid" in controller
assert "userSelectedEnhancements" in controller
assert "enhancementsCapabilityConfirmed" in controller
assert "confirmEnhancementsWrite" not in controller
assert "enhancementsWriteGeneration" not in controller
assert "QTimer::singleShot" not in controller

# Qt's exact device ID must reach the Windows endpoint selector. Friendly-name
# fallback remains for multimedia backends whose IDs are not endpoint IDs.
assert "const QByteArray& DeviceId" in microphone_header
assert "ControlMicrophone(description, inputDevice.id())" in main
assert "selectMicByEndpointId(endpointId)" in controller
assert "reselectingSameEndpoint" in controller
assert "if (!sameEndpoint)" in controller
assert "d->enhancementsCapabilityConfirmed = false" in controller

# Windows 11 exposes a mode selector, not a Boolean checkbox. Keep the old
# checkbox for non-Windows builds while presenting a two-state master selector
# on Windows. The Boolean value must come from item data rather than labels.
assert 'name="MicrophoneEnhancementsModeComboBox"' in ui
assert "Use Windows device effects" in ui
assert "MICROPHONE_EFFECTS_OFF_INDEX, false" in main
assert "MICROPHONE_EFFECTS_WINDOWS_INDEX, true" in main
assert "currentData().toBool()" in main
assert "on_MicrophoneEnhancementsModeComboBox_currentIndexChanged" in main
assert "on_MicrophoneEnhancementsModeComboBox_currentIndexChanged" in main_header

availability_start = main.index(
    "void MainWindow::SetMicrophoneEnhancementsUiAvailable")
availability_end = main.index(
    "void MainWindow::SetMicrophoneEnhancementsUiState", availability_start)
availability = main[availability_start:availability_end]
assert "#if defined(Q_OS_WIN)" in availability
assert "MicrophoneEnhancementsModeComboBox->setVisible(available)" in availability
assert "MicrophoneEnhancementsCheckBox->setVisible(false)" in availability
assert "#else" in availability
assert "MicrophoneEnhancementsCheckBox->setVisible(available)" in availability
assert "MicrophoneEnhancementsModeComboBox->setVisible(false)" in availability

# Endpoint binding may discover capabilities and mirror state, but selecting a
# microphone must not write either processing property.
bind_start = main.index("void MainWindow::BindSelectedMicrophoneControls")
bind_end = main.index(
    "void MainWindow::RestoreMicrophoneEnhancementsAfterAutomaticRebind",
    bind_start)
bind_controls = main[bind_start:bind_end]
assert "GetMicrophoneAGC()" in bind_controls
assert "GetMicrophoneEnhancements()" in bind_controls
assert "SetMicrophoneAGC(" not in bind_controls
assert "SetMicrophoneEnhancements(" not in bind_controls
assert "QThread::msleep" not in bind_controls

# Recovery writes are narrowly scoped to the enhancement state of a proven
# automatic same-device rebind. They must never become another AGC policy.
restore_start = bind_end
restore_end = main.index(
    "void MainWindow::EnforceLiveMicrophoneProcessingPolicy",
    restore_start)
restore_after_rebind = main[restore_start:restore_end]
assert "SetMicrophoneEnhancements(enabled)" in restore_after_rebind
assert "SetMicrophoneAGC(" not in restore_after_rebind

# All automatic processing-state Off writes belong to the Live-start policy.
#
# Phase 1 changed the enhancements rule here. The write is now unconditional:
# capability detection is a read, and on Windows the master property does not
# exist until it is written, so gating the write on detection skipped exactly
# the endpoints running Windows effects and left the property absent so the
# next detection failed identically. The assertions below pin that inversion
# shut - the enforcement path must contain no capability test and must not use
# the gated UI-facing setter. AGC behavior is deliberately unchanged.
live_policy_start = restore_end
live_policy_end = main.index(
    "QString MainWindow::CurrentWatchPosition", live_policy_start)
live_policy = main[live_policy_start:live_policy_end]
assert "SetMicrophoneAGC(false)" in live_policy
assert "ForceMicrophoneEnhancementsOff()" in live_policy
assert "SetMicrophoneEnhancementsUiState(false)" in live_policy
assert "MicrophoneHasEnhancements()) return" not in live_policy
assert "SetMicrophoneEnhancements(" not in live_policy
assert "MicrophoneEnhancementsUiRequestsEffects()" not in live_policy

def code_only(text):
    """Strip // and /* */ comments so assertions test code, not commentary."""
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


# The unconditional writer must not reintroduce a capability gate of its own.
force_start = controller.index("MicrophoneProcessingWrite ForceMicrophoneEnhancementsOff")
force = code_only(
    controller[force_start:controller.index("QString MicrophoneEnhancementsDiagnostics",
                                            force_start)])
assert "hasAudioEnhancements" not in force
assert "setAudioEnhancementsEnabled(false)" in force

# The gated UI path must survive for the selector; only the Live path is ungated.
assert "bool SetMicrophoneEnhancements(bool enabled)" in controller
assert "MicrophoneProcessingWrite" in microphone_header
assert "ForceMicrophoneEnhancementsOff" in microphone_header

# State reporting: an absent Fx-store value means Windows effects are running,
# not that the endpoint has no control. The endpoint-store copy is stale and
# must not be consulted for state, though it remains capability evidence.
status_start = api.index("WindowsAudioApi::getAudioEnhancementsStatus")
status = api[status_start:api.index("WindowsAudioApi::hasAudioEnhancements",
                                    status_start)]
assert "getSysFxFromFxStore" in status
assert "getSysFxFromEndpointStore" not in status
assert "return AudioBoolStatus::Enabled;" in status

# Phase 0.1: the diagnostic dump reports APO registrations from BOTH stores so
# that an endpoint-only registration is visible in the log. This must not change
# the capability rule itself, which still consults the Fx store alone (asserted
# by "getPropertyFromEndpointStore" not in capability, above).
assert "describeRegistrationKeys" in api
assert "FxStore registrations:" in api
assert "EndpointStore registrations:" in api
assert "registered=" in api
assert "present-unrecognized=" in api
assert "read-failed=" in api
assert "struct AudioFxRegistrationKey" in api
assert "PreMixEffectClsid" in api
assert "CompositeFX_EndpointEffectClsid" in api

# The dump helper must be defined ahead of the capability function so that its
# endpoint-store access cannot be mistaken for part of the capability rule.
assert api.index("describeRegistrationKeys") < api.index(
    "WindowsAudioApi::hasAudioEnhancements")

# C5: the effect-pack binding is an additional capability signal, reachable as a
# top-level Fx-store value. It closes the virgin-endpoint gap, where Windows runs
# its own effects with no master value and no per-endpoint APO registration.
#
# It is undocumented and not state-dependable, so two things are pinned here: it
# must be consulted only for capability, never for state, and it must be checked
# after every documented signal so anything Microsoft documents decides first.
assert "LOCAL_AUDIO_FX_EFFECT_PACK_KEY" in api
assert "LOCAL_AUDIO_FX_EFFECT_PACK_GUID" in api
assert "LOCAL_AUDIO_FX_EFFECT_PACK_KEY" not in status
assert "FxStore effect pack:" in api

capability_code = code_only(capability)
assert "LOCAL_AUDIO_FX_EFFECT_PACK_KEY" in capability_code
assert capability_code.index("LOCAL_AUDIO_FX_REGISTRATION_KEYS") < \
    capability_code.index("LOCAL_AUDIO_FX_EFFECT_PACK_KEY")
assert capability_code.index("getSysFxFromEndpointStore") < \
    capability_code.index("LOCAL_AUDIO_FX_EFFECT_PACK_KEY")

# Phase 0 diagnostic instrumentation. Every point at which the processing
# state is observed or changed must leave property-store evidence in the log,
# including the paths on which no enhancements write is issued at all.
assert "QString MicrophoneEnhancementsDiagnostics();" in microphone_header
assert "audioEnhancementsDiagnostics" in controller
assert "d->api.hasAudioEnhancements(toWide(d->selectedEndpointId))" in controller
assert "void MainWindow::LogMicrophoneEnhancementsDiagnostics" in main
assert "LogMicrophoneEnhancementsDiagnostics" in main_header
assert 'LogMicrophoneEnhancementsDiagnostics(\n        QStringLiteral("endpoint bind"))' \
    in bind_controls
assert '"live policy: before"' in live_policy
assert '"live policy: after"' in live_policy

# The diagnostics accessor must not latch the retained-capability flag, or the
# act of reading the evidence would destroy the condition being diagnosed.
diagnostics_start = controller.index(
    "QString WindowsAudioQtController::audioEnhancementsDiagnostics")
diagnostics = controller[
    diagnostics_start:controller.index("bool WindowsAudioQtController::setMicGainPercent",
                                       diagnostics_start)]
assert "enhancementsCapabilityConfirmed = true" not in diagnostics

assert "ConfigureSoundCard" not in main
assert "preserveEnhancementsSelection" not in main
assert "preserveEnhancementsSelection" not in main_header

load_devices_start = main.index("void MainWindow::RefreshAudioDevices")
load_devices_end = main.index("void MainWindow::LoadIntegrationTimes", load_devices_start)
load_devices = main[load_devices_start:load_devices_end]
assert "const QAudioDevice previousInputDevice" in load_devices
assert "const bool previousEnhancementsRequested" in load_devices
assert "ApplyInputDeviceSelection(selectedIndex);" in load_devices
assert "if (preservedPreviousInput)" in load_devices
assert "RestoreMicrophoneEnhancementsAfterAutomaticRebind" in load_devices
assert "preserveIdleInputSelection" in load_devices[
    load_devices.index("const bool preservedPreviousInput"):
    load_devices.index("ApplyInputDeviceSelection(selectedIndex);")
]
assert load_devices.index("ApplyInputDeviceSelection(selectedIndex);") < \
    load_devices.index("RestoreMicrophoneEnhancementsAfterAutomaticRebind")

# Preserve the enhancement selection only for a same-logical-device-set
# Windows re-enumeration. A genuine idle hot-plug must reapply the established
# preferred microphone order.
input_change_start = main.index("void MainWindow::InputDevicesChanged")
input_change_end = main.index("void MainWindow::CreateGraphs", input_change_start)
input_change = main[input_change_start:input_change_end]
assert "displayedLogicalInputs == availableLogicalInputs" in input_change
assert "RefreshAudioDevices(preserveIdleInputSelection)" in input_change
assert "RefreshAudioDevices(false);" in main[
    main.index("void MainWindow::LoadAudioDevices"):
    main.index("void MainWindow::RefreshAudioDevices")
]
assert "preserveIdleInputSelection" in load_devices
assert "PreferredAudioDevices" in load_devices

live_start = main[
    main.index("void MainWindow::LiveStart"):
    main.index("void MainWindow::PlaybackStart")
]
assert "EnforceLiveMicrophoneProcessingPolicy();" in live_start

manual_selection = main[
    main.index("void MainWindow::on_InputDeviceComboBox_currentIndexChanged"):
    main.index("void MainWindow::ApplyInputDeviceSelection")
]
assert "ApplyInputDeviceSelection(index);" in manual_selection
assert "RestoreMicrophoneEnhancementsAfterAutomaticRebind" not in manual_selection
assert "EnforceLiveMicrophoneProcessingPolicy" not in manual_selection

apply_selection = main[
    main.index("void MainWindow::ApplyInputDeviceSelection"):
    main.index("void MainWindow::on_SampleRatesComboBox_currentIndexChanged")
]
assert "BindSelectedMicrophoneControls();" in apply_selection
assert "RestoreMicrophoneEnhancementsAfterAutomaticRebind" not in apply_selection
assert "EnforceLiveMicrophoneProcessingPolicy" not in apply_selection

ensure_worker = main[
    main.index("bool MainWindow::EnsureMeasurementWorkerRunning"):
    main.index("void MainWindow::StartMeasurementMonitoring")
]
assert "BindSelectedMicrophoneControls();" in ensure_worker
assert "EnforceLiveMicrophoneProcessingPolicy();" in ensure_worker
assert ensure_worker.index("BindSelectedMicrophoneControls();") < \
    ensure_worker.index("EnforceLiveMicrophoneProcessingPolicy();")

# Named effects nest under the master switch. The design document previously
# asserted the opposite - that Voice Focus was outside this property's control -
# which field testing disproved: writing Disable_SysFx removed the Voice Focus
# row from Windows 11 Settings. The old assertion pinned that error in place, so
# it is replaced rather than kept.
assert "Voice Focus" in design
assert "not controlled by `PKEY_AudioEndpoint_Disable_SysFx`" not in design
assert "children of the master switch" in design
assert "beyond the documented contract" in design
assert "deliberately not stored" in design
assert "Linux and Apple" in design
assert "without modifying either property" in design
assert "Selecting a microphone no longer changes" in release_notes
assert "Live Start continues to disable AGC" in release_notes

print("Windows enhancements-control verification passed.")
