/*
 * ChronoPulse macOS Qt Installer Framework controller.
 *
 * ChronoPulse has one required component and one fixed, system-wide
 * installation location. Hiding these two pages avoids presenting choices
 * that are not meaningful while preserving the standard IFW welcome,
 * license, ready, progress, and finished pages.
 */
function Controller()
{
    installer.setDefaultPageVisible(QInstaller.TargetDirectory, false);
    installer.setDefaultPageVisible(QInstaller.ComponentSelection, false);
}
