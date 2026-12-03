#!/usr/bin/env python3
from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ET

root = Path(__file__).resolve().parents[1]
cpp = (root / 'MainWindow.cpp').read_text(encoding='utf-8')
hdr = (root / 'MainWindow.h').read_text(encoding='utf-8')
ui_path = root / 'MainWindow.ui'
ui = ui_path.read_text(encoding='utf-8')
ET.parse(ui_path)

errors = []

def require(text, where, message):
    if text not in where:
        errors.append(message)

require('void    ResetRunningMeasurement(void);', hdr,
        'ResetRunningMeasurement declaration is missing')
require('void    UpdateResetButtonEnabled(void);', hdr,
        'UpdateResetButtonEnabled declaration is missing')
require('bool    RestartPositionCaptureForReset(QString* errorMessage);', hdr,
        'position-capture reset helper declaration is missing')
require('<widget class="QPushButton" name="ResetPushButton">', ui,
        'ResetPushButton is missing')

reset_ui = re.search(
    r'<widget class="QPushButton" name="ResetPushButton">(.*?)</widget>',
    ui, re.S)
if not reset_ui or '<property name="enabled">' not in reset_ui.group(1) \
        or '<bool>false</bool>' not in reset_ui.group(1):
    errors.append('ResetPushButton must be disabled in the designer baseline')

require('this, &MainWindow::ResetRunningMeasurement', cpp,
        'ResetPushButton is not connected to the running-reset handler')
require('mWorkerSessionState == WorkerSessionState::Running', cpp,
        'running state is not part of reset enable logic')
require('mMeasurementTimingPhase == MeasurementTimingPhase::Measuring', cpp,
        'measurement phase is not part of reset enable logic')
require('RestartMeasurementEpoch(', cpp,
        'running reset does not use the synchronized measurement-epoch helper')
require('RestartPositionCaptureForReset(errorMessage)', cpp,
        'synchronized reset does not restart the active position capture')
require('discardPositionCapture(', cpp,
        'pre-reset staged position samples are not discarded')
require('mMeasurementPhaseElapsed.restart();', cpp,
        'measurement timer is not restarted')
require('StartMeasurementMonitoring();', cpp,
        'no-data monitoring is not restarted')
require('MainThrd_LastTotalSamplesWritten', cpp,
        'unread pre-reset source samples are not skipped')

# Every live display family must have an explicit clear/reset path.
for snippet, name in [
    ('ConfigureSoundScope();', 'Sound Scope'),
    ('mBeatScopeAdapter.reset(EffectiveSampleRate());', 'Beat Scope adapter'),
    ('ui->BeatScope->reset();', 'Beat Scope widget'),
    ('ResetAdvancedEventScope();', 'Advanced Event Scopes'),
    ('mSignalScopeAdapter.reset(', 'Signal Scopes'),
    ('ui->EventScopePlot->graph(i)->data()->clear();', 'Event Scope history'),
    ('for (QCustomPlot* plot : EventScopePlots())', 'Event Scope views'),
    ('EventsReset();', 'Rate Scope and analytics'),
    ('UpdateLiveMeasurementDisplay();', 'live measurement readouts'),
]:
    require(snippet, cpp, f'{name} is not reset')

handler = re.search(
    r'void MainWindow::ResetRunningMeasurement\(void\)\s*\{(.*?)\n\}',
    cpp, re.S)
if not handler:
    errors.append('ResetRunningMeasurement implementation is missing')
else:
    body = handler.group(1)
    forbidden = [
        'StopWorkerSession(', 'StartAudioThread(', 'StartPlaybackThread(',
        'StartSimThread(', 'BindSelectedMicrophoneControls(',
        'EnforceLiveMicrophoneProcessingPolicy(', 'AudioCloseCheck('
    ]
    for call in forbidden:
        if call in body:
            errors.append(f'running reset must not call {call}')

# The old inverse state must not return.
if 'reset->setEnabled(true);' in cpp:
    errors.append('Reset button is still explicitly enabled in stopped mode')

if errors:
    print('Running-reset verification FAILED:')
    for error in errors:
        print(f'  - {error}')
    sys.exit(1)

print('Running-reset verification passed.')
