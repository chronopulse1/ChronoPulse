#include "WatchAnalysis/PositionPresentation.h"
#include "WatchAnalysis/PositionSetDefinition.h"
#include "WatchAnalysis/PositionCharacteristicCalculator.h"
#include "Isochronism/IsochronismModel.h"

#include <QCoreApplication>
#include <QFile>
#include <QPointF>
#include <QSet>
#include <QXmlStreamReader>

#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>

namespace
{
using WatchAnalysis::PositionNomenclature;
constexpr double kPi = 3.14159265358979323846;

void require(bool condition, const QString& message)
{
    if (!condition)
        throw std::runtime_error(message.toStdString());
}

void requireNear(double actual, double expected, const QString& message)
{
    require(std::isfinite(actual) && std::abs(actual - expected) < 1.0e-9, message);
}

QPointF crownMarker(const QString& theme, const QString& icon)
{
    const QString path = QStringLiteral(":/themes/%1/%2").arg(theme, icon);
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), QStringLiteral("Missing packaged icon: ") + path);
    QXmlStreamReader xml(&file);
    QPointF marker;
    int markers = 0;
    while (!xml.atEnd())
    {
        xml.readNext();
        if (!xml.isStartElement() || xml.name() != QLatin1String("circle"))
            continue;
        const auto attributes = xml.attributes();
        if (attributes.value(QLatin1String("r")) != QLatin1String("5.0"))
            continue;
        bool xValid = false;
        bool yValid = false;
        const double x = attributes.value(QLatin1String("cx")).toDouble(&xValid);
        const double y = attributes.value(QLatin1String("cy")).toDouble(&yValid);
        require(xValid && yValid, QStringLiteral("Invalid crown marker: ") + path);
        marker = QPointF(x, y);
        ++markers;
    }
    require(!xml.hasError() && markers == 1, QStringLiteral("Invalid position SVG: ") + path);
    return marker;
}

void verifyCatalogAndPhysicalOrientation()
{
    struct ExpectedPosition
    {
        const char* canonical;
        const char* dial;
        const char* dialIcon;
        double uppermostHour;
    };
    const std::array<ExpectedPosition, 8> expected{{
        {"CL", "6H", "H6.svg", 6.0},
        {"CD-", "7:30H", "H730.svg", 7.5},
        {"CD", "9H", "H9.svg", 9.0},
        {"CD+", "10:30H", "H1030.svg", 10.5},
        {"CR", "12H", "H12.svg", 12.0},
        {"CU+", "1:30H", "H130.svg", 1.5},
        {"CU", "3H", "H3.svg", 3.0},
        {"CU-", "4:30H", "H430.svg", 4.5}
    }};

    QSet<QString> uniqueDialLabels;
    for (const ExpectedPosition& value : expected)
    {
        const QString canonical = QString::fromLatin1(value.canonical);
        const QString dial = QString::fromLatin1(value.dial);
        const QString padded = QStringLiteral("  %1  ").arg(canonical.toLower());
        require(WatchAnalysis::shortPositionName(padded, PositionNomenclature::Crown) == canonical,
                QStringLiteral("Canonical position changed: ") + canonical);
        require(WatchAnalysis::shortPositionName(padded, PositionNomenclature::Dial) == dial,
                QStringLiteral("Wrong uppermost dial mark: ") + canonical);
        require(WatchAnalysis::longPositionName(canonical, PositionNomenclature::Dial).startsWith(dial),
                QStringLiteral("Tooltip disagrees with label: ") + canonical);
        const QString dialIcon = WatchAnalysis::positionIconFileName(canonical, PositionNomenclature::Dial);
        const QString crownIcon = WatchAnalysis::positionIconFileName(canonical, PositionNomenclature::Crown);
        require(dialIcon == QString::fromLatin1(value.dialIcon),
                QStringLiteral("Wrong dial icon: ") + canonical);
        require(!uniqueDialLabels.contains(dial), QStringLiteral("Duplicate dial label: ") + dial);
        uniqueDialLabels.insert(dial);

        // The crown starts at 3 o'clock when 12 is uppermost. A different
        // uppermost hour rotates it counter-clockwise in screen coordinates.
        const double angle = -value.uppermostHour * kPi / 6.0;
        const QPointF expectedMarker(32.0 + 25.8 * std::cos(angle),
                                     32.0 + 25.8 * std::sin(angle));
        for (const QString& theme : {QStringLiteral("ControlIcons"),
                                     QStringLiteral("LightControlIcons")})
        {
            const QPointF crown = crownMarker(theme, crownIcon);
            const QPointF dialMarker = crownMarker(theme, dialIcon);
            require(crown == dialMarker, QStringLiteral("Crown/Dial icon mismatch: ") + canonical);
            require(std::abs(dialMarker.x() - expectedMarker.x()) < 0.001
                        && std::abs(dialMarker.y() - expectedMarker.y()) < 0.001,
                    QStringLiteral("Icon shows the wrong physical orientation: ") + canonical);
        }
    }

    for (const QString& canonical : {QStringLiteral("DU"), QStringLiteral("DD")})
    {
        require(WatchAnalysis::shortPositionName(canonical, PositionNomenclature::Dial) == canonical,
                QStringLiteral("Horizontal label changed"));
        require(WatchAnalysis::positionIconFileName(canonical, PositionNomenclature::Dial)
                    == WatchAnalysis::positionIconFileName(canonical, PositionNomenclature::Crown),
                QStringLiteral("Horizontal icon changed"));
    }
    require(WatchAnalysis::shortPositionName(QStringLiteral(" unknown "), PositionNomenclature::Dial)
                == QStringLiteral("UNKNOWN"), QStringLiteral("Unknown-position fallback changed"));
}

void verifyAnalyticalPositionContracts()
{
    require(WatchAnalysis::deltaRateLabel(PositionNomenclature::Crown)
                == QStringLiteral("Delta Rate (CL - CU)"), QStringLiteral("Crown delta-rate operands changed"));
    require(WatchAnalysis::deltaRateLabel(PositionNomenclature::Dial)
                == QStringLiteral("Delta Rate (6H - 3H)"), QStringLiteral("Dial delta-rate operands are stale"));

    int excluded = 0;
    for (const char* canonical : Isochronism::kRequiredPositions)
    {
        const bool twelveH = WatchAnalysis::shortPositionName(
            QString::fromLatin1(canonical), PositionNomenclature::Dial) == QStringLiteral("12H");
        require(Isochronism::isNihsImPosition(canonical) == !twelveH,
                QStringLiteral("ISO exclusion disagrees with the position catalog"));
        if (twelveH)
            ++excluded;
    }
    require(excluded == 1, QStringLiteral("ISO must omit exactly one physical 12H position"));

    // Switching presentation must never change a saved position key or set.
    for (int mode : {3, 5, 6, 10})
    {
        const QStringList canonical = WatchAnalysis::positionSetDefinition(mode).positions;
        const QStringList displayed = WatchAnalysis::displayedPositionNames(canonical, PositionNomenclature::Dial);
        require(canonical.size() == mode && displayed.size() == mode,
                QStringLiteral("Position-set membership changed"));
        require(QSet<QString>(displayed.cbegin(), displayed.cend()).size() == mode,
                QStringLiteral("Position set contains duplicate dial labels"));
        require(WatchAnalysis::positionSetDefinition(mode).positions == canonical,
                QStringLiteral("Presentation modified canonical keys"));
    }

    // Preserve the documented crown-angle reference for DVm/Phi. Generate
    // known sinusoidal position rates, then recover their direction/range.
    struct CrownAngle { const char* position; double degrees; };
    const std::array<CrownAngle, 4> orientations{{
        {"CR", 0.0}, {"CD", 90.0}, {"CL", 180.0}, {"CU", 270.0}
    }};
    for (double expectedPhi : {0.0, 45.0, 90.0, 180.0, 270.0, 315.0})
    {
        QVector<WatchPositionStatistics> statistics;
        for (const CrownAngle& orientation : orientations)
        {
            WatchPositionStatistics statistic;
            statistic.position = QString::fromLatin1(orientation.position);
            statistic.sampleCount = 10;
            statistic.averageAmplitudeDegrees = 270.0;
            statistic.averageRateSecondsPerDay = 7.0 - 4.0 * std::cos(
                (orientation.degrees - expectedPhi) * kPi / 180.0);
            statistics.push_back(statistic);
        }
        const auto result = WatchAnalysis::calculateDvmPhi(statistics);
        require(result.valid && result.phiValid, QStringLiteral("Cardinal fit should be valid"));
        requireNear(result.dvmSecondsPerDay, 8.0, QStringLiteral("DVm magnitude changed"));
        const double difference = std::remainder(result.phiDegrees - expectedPhi, 360.0);
        requireNear(difference, 0.0, QStringLiteral("Phi crown-angle reference changed"));
    }
}
} // namespace

int main(int argc, char** argv)
{
    QCoreApplication application(argc, argv);
    try
    {
        verifyCatalogAndPhysicalOrientation();
        verifyAnalyticalPositionContracts();
        std::cout << "PositionNomenclatureTests: PASS\n";
        return EXIT_SUCCESS;
    }
    catch (const std::exception& error)
    {
        std::cerr << "PositionNomenclatureTests: FAIL: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
