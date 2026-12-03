#include "ChronoPulseBeatScopeTheme.h"

namespace ChronoPulseBeatScopeTheme {

BeatScopeRenderOptions makeRenderOptions(bool lightTheme) {
    BeatScopeRenderOptions opt;
    opt.amplitudeScaleMode = BeatScopeAmplitudeScaleMode::SharedAutoScale;
    opt.fixedFullScale = 1.0f;
    opt.drawTimeLabels = true;
    opt.drawPanelLegend = true;

    if (lightTheme) {
        opt.outerBackgroundColor = QColor(242, 246, 250);
        opt.panelBackgroundColor = QColor(255, 255, 255);
        opt.minorGridColor = QColor(157, 178, 194, 80);
        opt.majorGridColor = QColor(95, 127, 150, 135);
        opt.zeroLineColor = QColor(64, 90, 110);
        opt.waveformColor = QColor(154, 101, 0);
        opt.aMarkerColor = QColor(0, 127, 168);
        opt.cMarkerColor = QColor(181, 29, 115);
        opt.degreeScaleColor = QColor(154, 101, 0);
        opt.degreeTextColor = QColor(98, 66, 0);
        opt.packetWindowColor = QColor(0, 127, 168, 35);
    } else {
        opt.outerBackgroundColor = QColor(10, 24, 40);
        opt.panelBackgroundColor = QColor(13, 27, 45);
        opt.minorGridColor = QColor(74, 105, 132, 36);
        opt.majorGridColor = QColor(74, 105, 132, 72);
        opt.zeroLineColor = QColor(206, 222, 238);
        opt.waveformColor = QColor(230, 246, 255);
        opt.aMarkerColor = QColor(46, 208, 255);
        opt.cMarkerColor = QColor(255, 92, 186);
        opt.degreeScaleColor = QColor(255, 184, 77);
        opt.degreeTextColor = QColor(255, 222, 170);
        opt.packetWindowColor = QColor(46, 208, 255, 46);
    }
    return opt;
}

}
