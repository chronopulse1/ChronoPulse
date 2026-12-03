from pathlib import Path
from lxml import etree
root = Path(__file__).resolve().parents[1]
ui = etree.parse(str(root / 'MainWindow.ui'))
setup = ui.xpath('.//widget[@name="SetupTabWidget"]')[0]
tabs = [w.get('name') for w in setup if w.tag == 'widget']
assert tabs.index('MonitorSetupTab') == tabs.index('InputSetupTab') + 1
assert tabs.index('PositionsSetupTab') == tabs.index('MonitorSetupTab') + 1
monitor = ui.xpath('.//widget[@name="MonitorSetupTab"]')[0]
for name in ('MonitorModeComboBox', 'OutputDeviceLabel', 'OutputDeviceComboBox',
             'OutputGainLabel', 'OutputGainHorizontalSlider',
             'OutputGainValueLabel', 'MonitorInterferenceWarningLabel'):
    assert len(monitor.xpath(f'.//widget[@name="{name}"]')) == 1, name
assert monitor.xpath('./attribute[@name="title"]/string/text()') == ['Monitor']
assert monitor.xpath('.//widget[@name="OutputGainLabel"]//property[@name="text"]/string/text()') == ['Output Gain']
print('Monitor tab verification passed.')
