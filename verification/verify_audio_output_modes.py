#!/usr/bin/env python3
from pathlib import Path
from lxml import etree

root = Path(__file__).resolve().parents[1]
cpp = (root / 'MainWindow.cpp').read_text(encoding='utf-8')
hdr = (root / 'MainWindow.h').read_text(encoding='utf-8')
engine_h = (root / 'AudioOutputEngine.h').read_text(encoding='utf-8')
engine_cpp = (root / 'AudioOutputEngine.cpp').read_text(encoding='utf-8')
ui = etree.parse(str(root / 'MainWindow.ui'))

combo = ui.xpath('.//widget[@name="MonitorModeComboBox"]')[0]
items = combo.xpath('./item/property[@name="text"]/string/text()')
assert items == ['None', 'Monitor', 'Beat Tone'], items
assert 'ui->MonitorModeComboBox->setCurrentIndex(0);' in cpp
assert 'audio_output_mode' not in cpp.lower()
assert 'MonitorAudioCheckBox' not in (cpp + hdr + etree.tostring(ui).decode())

for token in ('None = 0', 'Monitor = 1', 'BeatTone = 2'):
    assert token in engine_h, token
for token in ('AudioOutputMode::Monitor', 'AudioOutputMode::BeatTone'):
    assert token in engine_cpp + cpp, token
assert 'mMode != AudioOutputMode::Monitor' in engine_cpp
assert 'mMode != AudioOutputMode::BeatTone' in engine_cpp

warning = ui.xpath('.//widget[@name="MonitorInterferenceWarningLabel"]//property[@name="text"]/string/text()')
assert warning and 'false detections' in warning[0]
assert 'Use headphones' in warning[0]
assert 'Output Gain' in warning[0]
print('Exclusive audio output mode verification passed.')
