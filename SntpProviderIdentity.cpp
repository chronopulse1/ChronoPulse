#include "SntpProviderIdentity.h"

namespace SntpProviderIdentity
{
namespace
{
QString normalizedHost(const QString& hostname)
{
    QString result = hostname.trimmed().toLower();
    while (result.endsWith(QLatin1Char('.')))
        result.chop(1);
    return result;
}

bool serviceHostInDomain(const QString& host,
                         const QString& servicePrefix,
                         const QString& domain)
{
    return host.endsWith(domain)
        && host.startsWith(servicePrefix)
        && (host.size() == domain.size() + servicePrefix.size()
            || host.at(servicePrefix.size()).isDigit()
            || host.at(servicePrefix.size()) == QLatin1Char('-'));
}
}

QString canonicalForHost(const QString& hostname)
{
    const QString host = normalizedHost(hostname);
    if (host.isEmpty())
        return {};

    if (host == QStringLiteral("pool.ntp.org")
        || host.endsWith(QStringLiteral(".pool.ntp.org")))
    {
        return QStringLiteral("ntp-pool-project");
    }

    if (host == QStringLiteral("time.google.com")
        || serviceHostInDomain(host,
                               QStringLiteral("time"),
                               QStringLiteral(".google.com")))
    {
        return QStringLiteral("google-public-ntp");
    }

    if (host == QStringLiteral("time.cloudflare.com"))
        return QStringLiteral("cloudflare-public-ntp");

    if (host == QStringLiteral("time.windows.com")
        || host == QStringLiteral("time.microsoft.com"))
    {
        return QStringLiteral("microsoft-time");
    }

    if (host == QStringLiteral("time.apple.com")
        || serviceHostInDomain(host,
                               QStringLiteral("time"),
                               QStringLiteral(".apple.com")))
    {
        return QStringLiteral("apple-time");
    }

    if (host == QStringLiteral("ntp.ubuntu.com")
        || serviceHostInDomain(host,
                               QStringLiteral("ntp"),
                               QStringLiteral(".ubuntu.com")))
    {
        return QStringLiteral("ubuntu-ntp");
    }

    if (host == QStringLiteral("time.nist.gov")
        || serviceHostInDomain(host,
                               QStringLiteral("time"),
                               QStringLiteral(".nist.gov")))
    {
        return QStringLiteral("nist-internet-time");
    }

    return host;
}
}
