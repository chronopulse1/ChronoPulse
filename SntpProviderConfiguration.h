#ifndef SNTPPROVIDERCONFIGURATION_H
#define SNTPPROVIDERCONFIGURATION_H

#include <QString>
#include <QStringList>

/**
 * Shared parsing and validation for the user-configurable SNTP provider list.
 *
 * The first configured entry is the preferred provider. SntpClient rotates
 * scheduled observations through the remaining distinct provider
 * organizations and may use them as fallbacks within a failed polling slot.
 * Keeping defaults and normalization here prevents the UI, persistence layer,
 * and transport from silently disagreeing about the active provider set.
 */
namespace SntpProviderConfiguration
{
constexpr int kMaximumProviders = 16;

struct ValidationResult
{
    QStringList providers;
    QString errorMessage;

    bool isValid() const noexcept
    {
        return errorMessage.isEmpty() && !providers.isEmpty();
    }
};

QStringList defaultProviders();
QStringList splitText(const QString& text);
QString toText(const QStringList& providers);
ValidationResult validate(const QStringList& providers);
}

#endif // SNTPPROVIDERCONFIGURATION_H
