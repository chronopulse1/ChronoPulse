function Component()
{
    component.addStopProcessForUpdateRequest("ChronoPulse.exe");
}

Component.prototype.createOperations = function()
{
    component.createOperations();

    if (systemInfo.productType !== "windows")
        return;

    // The builder inserts an architecture-specific official Microsoft runtime
    // installer for MSVC packages; MinGW packages leave this value empty.
    // Extraction runs first. The shared runtime is intentionally not removed
    // when ChronoPulse is uninstalled. /norestart leaves reboot control to users.
    var vcRedistFile = "@VC_REDIST_FILE@";
    if (vcRedistFile !== "") {
        component.addElevatedOperation(
            "Execute", "{0,1638,3010}",
            "@TargetDir@/" + vcRedistFile, "/install", "/quiet", "/norestart"
        );
    }

    var executable = "@TargetDir@/ChronoPulse.exe";

    component.addOperation(
        "CreateShortcut",
        executable,
        "@StartMenuDir@/ChronoPulse.lnk",
        "workingDirectory=@TargetDir@",
        "iconPath=" + executable,
        "iconId=0",
        "description=Launch ChronoPulse"
    );

    component.addOperation(
        "CreateShortcut",
        executable,
        "@DesktopDir@/ChronoPulse.lnk",
        "workingDirectory=@TargetDir@",
        "iconPath=" + executable,
        "iconId=0",
        "description=Launch ChronoPulse"
    );
}
