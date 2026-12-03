#!/usr/bin/env python3
from pathlib import Path

root = Path(__file__).resolve().parents[1]
engine_h = (root / 'AudioOutputEngine.h').read_text(encoding='utf-8')
engine = (root / 'AudioOutputEngine.cpp').read_text(encoding='utf-8')
main = (root / 'MainWindow.cpp').read_text(encoding='utf-8')

required = [
    'kBeatToneFrequencyHz = 1200.0',
    'kBeatToneDurationSeconds = 0.012',
    'RebuildBeatTone()',
    'mBeatTone.resize',
    'class BeatToneStream final : public QIODevice',
    'mSink->start(mBeatToneStream);',
    'std::array<qint64, kMaximumScheduledTones>',
    'void AudioOutputEngine::ScheduleBeatTone',
    'mBeatToneStream->Schedule(absoluteSampleIndex, sourceSampleRate);',
    'emit LocalScheduleBeatTone(A_EventTime,',
]
for token in required:
    assert token in engine_h + engine + main, token

schedule_start = engine.index('void AudioOutputEngine::ScheduleBeatTone')
schedule_end = engine.index('void AudioOutputEngine::RebuildBeatTone', schedule_start)
schedule = engine[schedule_start:schedule_end]
for forbidden in ('std::sin(', 'std::cos(', 'resize(', 'new ', 'malloc'):
    assert forbidden not in schedule, f'per-beat path contains {forbidden}'

assert 'bytesFree() >= mBeatTone.size()' not in engine
assert 'mIoDevice->write(mBeatTone.constData()' not in engine
assert 'continuous pull stream' in engine
print('Beat tone efficiency and continuous-clock verification passed.')
