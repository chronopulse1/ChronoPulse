#!/usr/bin/env python3
from pathlib import Path

root = Path(__file__).resolve().parents[1]
main = (root / 'MainWindow.cpp').read_text(encoding='utf-8')
engine = (root / 'AudioOutputEngine.cpp').read_text(encoding='utf-8')

# LED/tone must be based on the analytics-accepted index, not every raw A event.
a_start = main.index('void MainWindow::A_Event(')
a_end = main.index('void MainWindow::SetBeatIndicatorState', a_start)
a_block = main[a_start:a_end]
assert a_block.index('mAnalytics.onA(A_EventTime);') < a_block.index('QueueBeatIndicator(A_EventTime);')
assert 'const bool acceptedAEvent = mAnalytics.onA(A_EventTime);' in a_block
assert 'acceptedAEvent' in a_block
assert 'emit LocalScheduleBeatTone(A_EventTime,' in a_block

# GUI LED timer must never directly trigger sound.
queue_start = main.index('void MainWindow::ProcessBeatIndicatorQueue')
queue_end = main.index('void MainWindow::SetLabelPixmapFromTheme', queue_start)
queue_block = main[queue_start:queue_end]
assert 'LocalScheduleBeatTone' not in queue_block
assert 'LocalPlayBeatTone' not in main

# Beat mode must keep QAudioSink active with a continuous pull stream.
for token in (
    'class BeatToneStream final : public QIODevice',
    'std::memset(data, 0',
    'mSink->start(mBeatToneStream);',
    'SetOutputBufferFrames',
    'sourceDelta * static_cast<double>(mFormat.sampleRate())',
    'If processing temporarily falls behind, never play a burst',
):
    assert token in engine, token

# The old sparse-write/drop path was the source of irregular Pi output.
for forbidden in (
    'if (mSink->bytesFree() >= mBeatTone.size())',
    'mIoDevice->write(mBeatTone.constData(), mBeatTone.size())',
):
    assert forbidden not in engine, forbidden

print('Raspberry Pi beat-tone timing verification passed.')
