from pathlib import Path
root = Path(__file__).resolve().parents[1]
cpp = (root / 'MainWindow.cpp').read_text(encoding='utf-8')
hdr = (root / 'MainWindow.h').read_text(encoding='utf-8')
for token in ('audio_monitor_output_name', 'mPreferredAudioOutputName',
              'mAudioOutputSelectionInitialized',
              'QMediaDevices::defaultAudioOutput()', 'Qt::CaseInsensitive',
              'SavePersistentUiSetting(QStringLiteral("audio_monitor_output_name")'):
    assert token in cpp + hdr, token
assert 'ui->MonitorModeComboBox->setCurrentIndex(0);' in cpp
assert 'audio_output_mode' not in cpp.lower()
print('Monitor output persistence verification passed.')
