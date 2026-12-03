#ifndef SNTPPROVIDERIDENTITY_H
#define SNTPPROVIDERIDENTITY_H

#include <QString>

/**
 * Canonical identities for independently operated public time services.
 *
 * DNS aliases and numbered hosts operated by the same organization must not
 * be counted as independent references. Unknown hostnames remain distinct so
 * private or user-supplied services can still participate without a built-in
 * registry. The identity is deliberately an internal stable token, not a
 * display name and not a claim of legal or metrological traceability.
 */
namespace SntpProviderIdentity
{
QString canonicalForHost(const QString& hostname);
}

#endif // SNTPPROVIDERIDENTITY_H
