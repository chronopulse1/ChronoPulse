#include "SntpProviderConfiguration.h"

#include "SntpProviderIdentity.h"

#include <QHostAddress>
#include <QRegularExpression>
#include <QSet>

namespace SntpProviderConfiguration
{
namespace
{
QString normalizedHost(const QString& value)
{
    QString host = value.trimmed().toLower();
    while (host.endsWith(QLatin1Char('.')))
        host.chop(1);
    return host;
}

bool isValidHostOrAddress(const QString& host)
{
    QHostAddress address;
    if (address.setAddress(host))
        return true;

    // QHostInfo accepts ordinary DNS names, including single-label names used
    // on private networks. Reject URLs, ports, paths, spaces, and other input
    // that cannot represent one host. DNS resolution remains authoritative.
    static const QRegularExpression hostPattern(
        QStringLiteral("^[a-z0-9](?:[a-z0-9_.-]{0,251}[a-z0-9])?$"));
    return host.size() <= 253 && hostPattern.match(host).hasMatch();
}
}

QStringList defaultProviders()
{
    return {
        QStringLiteral("time.google.com"),
        QStringLiteral("time.cloudflare.com"),
        QStringLiteral("pool.ntp.org"),
        QStringLiteral("time.windows.com")
    };
}

QStringList splitText(const QString& text)
{
    const QStringList values = text.split(
        QRegularExpression(QStringLiteral("[\\r\\n,;]+")),
        Qt::SkipEmptyParts);

    QStringList result;
    result.reserve(values.size());
    for (const QString& value : values) {
        const QString trimmed = value.trimmed();
        if (!trimmed.isEmpty())
            result.append(trimmed);
    }
    return result;
}

QString toText(const QStringList& providers)
{
    return providers.join(QLatin1Char('\n'));
}

ValidationResult validate(const QStringList& providers)
{
    ValidationResult result;
    QStringList nonEmpty;
    nonEmpty.reserve(providers.size());
    for (const QString& value : providers) {
        const QString host = normalizedHost(value);
        if (!host.isEmpty())
            nonEmpty.append(host);
    }

    if (nonEmpty.isEmpty()) {
        result.errorMessage = QStringLiteral(
            "Enter at least one SNTP/NTP provider hostname or IP address.");
        return result;
    }
    if (nonEmpty.size() > kMaximumProviders) {
        result.errorMessage = QStringLiteral(
            "Configure no more than %1 time providers.")
            .arg(kMaximumProviders);
        return result;
    }

    QSet<QString> providerIdentities;
    result.providers.reserve(nonEmpty.size());
    for (const QString& host : nonEmpty) {
        if (!isValidHostOrAddress(host)) {
            result.providers.clear();
            result.errorMessage = QStringLiteral(
                "Invalid time provider '%1'. Enter a hostname or IP address, "
                "not a URL or host:port value.")
                .arg(host);
            return result;
        }

        const QString identity = SntpProviderIdentity::canonicalForHost(host);
        if (identity.isEmpty() || providerIdentities.contains(identity))
            continue;

        providerIdentities.insert(identity);
        result.providers.append(host);
    }

    if (result.providers.isEmpty()) {
        result.errorMessage = QStringLiteral(
            "The time-provider list did not contain a usable provider.");
    }
    return result;
}
}
