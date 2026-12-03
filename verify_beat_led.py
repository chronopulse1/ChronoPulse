from pathlib import Path
import re, sys, xml.etree.ElementTree as ET
root=Path('.')
ui=(root/'MainWindow.ui').read_text()
cpp=(root/'MainWindow.cpp').read_text()
h=(root/'MainWindow.h').read_text()
ET.parse(root/'MainWindow.ui')
checks={
 'subtle LED exists': 'name="BeatLedLabel"' in ui,
 'lower-left geometry': '<x>8</x>' in ui and '<y>49</y>' in ui and '<width>9</width>' in ui,
 'A-event driven': 'QueueBeatIndicator(A_EventTime);' in cpp,
 'sample-index scheduling': 'sampleOffset * 1\'000\'000\'000.0' in cpp,
 'deliberate 300 ms delay': "visualDelayNs = 300'000'000LL" in cpp,
 'precise scheduler': 'mBeatLedSchedulerTimer.setTimerType(Qt::PreciseTimer)' in cpp,
 '35 ms pulse': 'mBeatLedOffTimer.start(35);' in cpp,
 'reset clears queue': 'mPendingBeatLedTimesNs.clear();' in cpp,
 'all-mode common A path': cpp.count('void MainWindow::A_Event(')==1,
 'no persistence setting': 'BeatLed' not in ''.join(p.read_text(errors='ignore') for p in root.glob('*Settings*')),
}
for k,v in checks.items(): print(('PASS' if v else 'FAIL'), k)
if not all(checks.values()): sys.exit(1)
