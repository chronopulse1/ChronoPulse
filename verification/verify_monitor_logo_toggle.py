#!/usr/bin/env python3
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
CPP = (ROOT / 'MainWindow.cpp').read_text(encoding='utf-8')
HDR = (ROOT / 'MainWindow.h').read_text(encoding='utf-8')
checks = {
    'logo installs event filter': 'ui->BrandLogoLabel->installEventFilter(this);' in CPP,
    'logo uses shared tooltip helper': 'UpdateMonitorLogoToolTip();' in CPP,
    'cycle helper declared': 'void    CycleAudioOutputModeFromLogo(void);' in HDR,
    'cycle helper implemented': 'void MainWindow::CycleAudioOutputModeFromLogo(void)' in CPP,
    'logo click has dedicated branch': 'if (watched == ui->BrandLogoLabel)' in CPP,
    'logo branch uses cycle helper': 'CycleAudioOutputModeFromLogo();' in CPP,
    'none advances to monitor': 'case AudioOutputMode::None: return AudioOutputMode::Monitor;' in CPP,
    'monitor advances to beat tone': 'case AudioOutputMode::Monitor: return AudioOutputMode::BeatTone;' in CPP,
    'beat tone advances to none': 'case AudioOutputMode::BeatTone: return AudioOutputMode::None;' in CPP,
    'cycle uses shared transition helper': 'NextAudioOutputMode(CurrentAudioOutputMode())' in CPP,
    'cycle resolves combo by mode data': 'ui->MonitorModeComboBox->findData(' in CPP,
    'tooltip uses shared transition helper': CPP.count('NextAudioOutputMode(CurrentAudioOutputMode())') >= 2,
    'tooltip documents full cycle': 'Cycle: None -> Monitor -> Beat Tone -> None.' in CPP,
    'unavailable output is guarded': 'No audio output device is available.' in CPP,
    'combo handler remains authority': 'emit LocalSetAudioOutputMode(mode);' in CPP,
    'startup mode is none': 'ui->MonitorModeComboBox->setCurrentIndex(0);' in CPP,
    'old two-state shortcut removed': 'setCurrentIndex(turnOff ? 0 : 1)' not in CPP,
}
failed = [name for name, ok in checks.items() if not ok]
for name, ok in checks.items():
    print(f"{'PASS' if ok else 'FAIL'}: {name}")
if failed:
    raise SystemExit('Monitor-logo cycle verification failed: ' + ', '.join(failed))
print('Monitor-logo audio-mode cycle verification passed.')
