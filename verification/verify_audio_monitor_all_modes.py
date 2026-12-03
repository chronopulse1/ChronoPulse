from pathlib import Path
root = Path(__file__).resolve().parents[1]
main = (root / 'MainWindow.cpp').read_text()
for worker in ('TAudioWorker', 'TPlaybackWorker', 'TSimWorker'):
    for signal, slot in [('LocalSetAudioOutputMode','SetAudioOutputMode'),
                         ('LocalSetAudioOutputGain','SetAudioOutputGain'),
                         ('LocalSetAudioOutputDevice','SetAudioOutputDevice'),
                         ('LocalScheduleBeatTone','ScheduleBeatTone')]:
        assert f'&MainWindow::{signal}' in main
        assert f'&{worker}::{slot}' in main
for file in ('AudioWorker.cpp', 'PlaybackWorker.cpp', 'SimWorker.cpp'):
    text = (root / file).read_text()
    assert 'WriteMonitorSamples' in text
    assert 'ScheduleBeatTone' in text
for file in ('PlaybackWorker.cpp', 'SimWorker.cpp'):
    assert 'QCoreApplication::processEvents' in (root / file).read_text()
assert 'ui->MonitorModeComboBox->setCurrentIndex(0);' in main
print('Audio output verification passed for Live, Playback, and Simulation.')
