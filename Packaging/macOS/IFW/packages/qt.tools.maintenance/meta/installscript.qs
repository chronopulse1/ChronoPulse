/*
 * Installs the signed ChronoPulse macOS maintenance-tool component as Qt
 * Installer Framework's actual maintenance-tool base binary.
 *
 * The package builder creates and signs ChronoPulseMaintenanceTool.app before
 * placing it in this component. Merely extracting that bundle is insufficient:
 * IFW must be told to use it when writing the installed maintenance tool.
 *
 * IFW 4.8 and newer extract a replacement bundle to a temporary directory so
 * an update never overwrites the maintenance tool that is currently running.
 * IFW moves the replacement to the installation root after operations finish.
 * Older IFW versions require the historical direct-to-root layout.
 */
function Component()
{
    component.ifwVersion = installer.value("FrameworkVersion");
    installer.installationStarted.connect(
        this, Component.prototype.onInstallationStarted);
}

Component.prototype.onInstallationStarted = function()
{
    if (installer.value("os") !== "mac")
        return;

    if (!component.updateRequested() && !component.installationRequested())
        return;

    if (installer.versionMatches(component.ifwVersion, "<4.8.0"))
    {
        component.installerBaseBinaryPath =
            "@TargetDir@/ChronoPulseMaintenanceTool.app";
    }
    else
    {
        component.installerBaseBinaryPath =
            "@TargetDir@/tmpMaintenanceToolApp/ChronoPulseMaintenanceTool.app";
    }

    installer.setInstallerBaseBinary(component.installerBaseBinaryPath);
}

Component.prototype.createOperationsForArchive = function(archive)
{
    // Use `var` for compatibility with the older QtScript engine used by the
    // legacy IFW versions that this branch explicitly supports.
    var useLegacyLayout = installer.value("os") !== "mac"
        || installer.versionMatches(component.ifwVersion, "<4.8.0");
    if (useLegacyLayout)
    {
        component.createOperationsForArchive(archive);
        return;
    }

    // Extract the signed app and maintenanceToolUpdater together. IFW 4.8+
    // promotes the replacement app from this directory only after the current
    // maintenance-tool process no longer needs its installed bundle.
    component.addOperation(
        "Extract", archive, "@TargetDir@/tmpMaintenanceToolApp");
}
