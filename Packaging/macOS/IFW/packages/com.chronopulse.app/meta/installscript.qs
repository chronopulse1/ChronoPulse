/*
 * ChronoPulse macOS component operations.
 *
 * The installation target is /Applications/ChronoPulse (see config.xml.in),
 * so the signed ChronoPulse.app is a real bundle inside /Applications where
 * Spotlight and Launchpad index it, exactly like any other Mac application.
 * The Qt IFW maintenance tool and component database live in the same folder
 * next to the bundle.
 *
 * No symlink into /Applications and no elevated operations are needed with
 * this layout. Earlier revisions installed to a hidden Application Support
 * directory and linked /Applications/ChronoPulse.app to it via elevated
 * Delete + CreateLink operations; that made the app invisible to Spotlight
 * (Library folders are excluded from indexing), showed a link badge in
 * Finder, and the Delete operation broke every uninstall on Qt IFW 4.x
 * ("Cannot restore backup file ... Unknown error", because the Delete backup
 * is never persisted across sessions). Do not reintroduce those operations.
 */
function Component()
{
}

Component.prototype.createOperations = function()
{
    component.createOperations();

    if (installer.value("os") !== "mac")
        return;

    // Undone at uninstall as well as before updates: requires ChronoPulse to
    // be closed before its files are touched.
    component.addStopProcessForUpdateRequest("ChronoPulse");
}
