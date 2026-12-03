@echo off
rem Compatibility entry point. This installer is built by Qt Installer
rem Framework's binarycreator.exe, not NSIS.
call "%~dp0build_windows_ifw_installer.bat" %*
exit /b %ERRORLEVEL%
