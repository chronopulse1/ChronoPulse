from pathlib import Path
root = Path(__file__).resolve().parents[1]
main = (root / 'MainWindow.cpp').read_text()
engine = (root / 'AudioOutputEngine.cpp').read_text()
ui = (root / 'MainWindow.ui').read_text()
for token in ('MonitorModeComboBox', 'OutputDeviceComboBox',
              'OutputGainHorizontalSlider', 'LocalSetAudioOutputMode',
              'LocalSetAudioOutputGain', 'LocalSetAudioOutputDevice'):
    assert token in main + ui, token
assert 'AudioOutputMode::Monitor' in engine
assert 'WriteMonitorSamples' in engine
assert 'audio_monitor_gain' in main
assert 'ui->MonitorModeComboBox->setCurrentIndex(0);' in main
assert 'audio_output_mode' not in main.lower()
print('Audio monitor verification passed.')
