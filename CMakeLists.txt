cmake_minimum_required(VERSION 3.16)

# Keep the CMake project version, Windows executable metadata, splash label,
# and installer version synchronized with the single version file.
set(_VERSION_FILE "${CMAKE_CURRENT_SOURCE_DIR}/ChronoPulseVersion")
if(EXISTS "${_VERSION_FILE}")
    file(READ "${_VERSION_FILE}" CHRONOPULSE_VERSION)
    string(STRIP "${CHRONOPULSE_VERSION}" CHRONOPULSE_VERSION)
else()
    set(CHRONOPULSE_VERSION "0.0.0")
    message(WARNING
        "Version file not found at ${_VERSION_FILE}; using 0.0.0")
endif()

# Preserve the release label, including suffixes such as 15.8p, in the UI.
# project(VERSION) and native version resources require its numeric part.
include("${CMAKE_CURRENT_SOURCE_DIR}/Packaging/ChronoPulseVersion.cmake")
chronopulse_parse_version("${CHRONOPULSE_VERSION}" CHRONOPULSE_NUMERIC_VERSION)
project(ChronoPulse VERSION ${CHRONOPULSE_NUMERIC_VERSION} LANGUAGES CXX)

include(CTest)

set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

# Build a self-contained Debian installer for Linux. This option changes only
# the packaged Linux installation layout; normal Windows, macOS, and ordinary
# Linux builds retain their existing behavior.
option(
    CHRONOPULSE_LINUX_DEB
    "Build a self-contained Linux .deb package"
    OFF
)

# Backward-compatible alias retained for the established Raspberry Pi package
# creator. New package scripts should use CHRONOPULSE_LINUX_DEB.
option(
    CHRONOPULSE_RASPBERRY_PI_DEB
    "Build a self-contained Raspberry Pi OS .deb package (legacy alias)"
    OFF
)

set(CHRONOPULSE_SELF_CONTAINED_LINUX_DEB OFF)
if(CHRONOPULSE_LINUX_DEB OR CHRONOPULSE_RASPBERRY_PI_DEB)
    set(CHRONOPULSE_SELF_CONTAINED_LINUX_DEB ON)
endif()

set(CHRONOPULSE_LINUX_PACKAGE_FLAVOR "linux" CACHE STRING
    "Label used by Linux package-build helpers (linux, raspberrypi, ubuntu-amd64)")
set(CHRONOPULSE_DEB_RELEASE "1" CACHE STRING
    "Debian package revision appended after the ChronoPulse version")

if(CHRONOPULSE_SELF_CONTAINED_LINUX_DEB)
    if(NOT UNIX OR APPLE)
        message(FATAL_ERROR
            "The self-contained Linux .deb package is supported only on Linux.")
    endif()

    # CPack stages the package below a temporary DESTDIR. A root prefix lets
    # relative destinations become /opt/chronopulse and /usr in the .deb.
    set(CMAKE_INSTALL_PREFIX "/" CACHE PATH
        "Install prefix used while building the Linux package" FORCE)
endif()

include(GNUInstallDirs)

if(CHRONOPULSE_SELF_CONTAINED_LINUX_DEB)
    # GNUInstallDirs applies a special /usr prefix transformation when the
    # install prefix is '/'.  Override its cached values after inclusion, but
    # still before Qt Core is found, so Qt's deployment API receives the exact
    # package-relative directories below.
    set(CMAKE_INSTALL_BINDIR "opt/chronopulse/bin" CACHE STRING
        "ChronoPulse packaged executable directory" FORCE)
    set(CMAKE_INSTALL_LIBDIR "opt/chronopulse/lib" CACHE STRING
        "ChronoPulse packaged library directory" FORCE)
    set(CMAKE_INSTALL_LIBEXECDIR "opt/chronopulse/libexec" CACHE STRING
        "ChronoPulse packaged helper directory" FORCE)
    set(CMAKE_INSTALL_DATAROOTDIR "usr/share" CACHE STRING
        "System data root used by the Linux package" FORCE)
    set(CMAKE_INSTALL_DATADIR "usr/share" CACHE STRING
        "System data directory used by the Linux package" FORCE)
endif()

if(MINGW)
    add_compile_options("-Wa,-mbig-obj")
endif()

if(MSVC)
    # Source/UI strings are UTF-8. Large plotting/UI translation units need
    # extended object sections with Microsoft's compiler as well as MinGW.
    add_compile_options(/utf-8 /bigobj)
    add_compile_definitions(NOMINMAX)
endif()

# QtGui performs an optional probe for Vulkan development headers when its
# CMake package is loaded. ChronoPulse is a Qt Widgets application and does
# not use Vulkan directly, so disable that optional lookup on Windows. This
# prevents the misleading "Could NOT find WrapVulkanHeaders" status line
# without adding an unnecessary Vulkan SDK dependency to the build machine.
if(WIN32)
    set(CMAKE_DISABLE_FIND_PACKAGE_WrapVulkanHeaders TRUE CACHE BOOL
        "ChronoPulse does not require the optional Qt Vulkan headers wrapper"
        FORCE)
endif()

find_package(QT NAMES Qt6 REQUIRED COMPONENTS Widgets Sql Network)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Core Sql Network)
find_package(Qt${QT_VERSION_MAJOR} COMPONENTS PrintSupport REQUIRED)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Multimedia Widgets MultimediaWidgets)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Native system-sleep inhibition via logind/elogind. No screensaver lock.
    find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS DBus)
endif()
if(QT_VERSION_MAJOR LESS 6 OR QT_VERSION VERSION_LESS 6.11)
    message(FATAL_ERROR
        "ChronoPulse ${CHRONOPULSE_VERSION} requires Qt 6.11 or newer for callback-based "
        "audio-clock calibration capture. The current Qt version is "
        "${QT_VERSION}.")
endif()
if(APPLE)
    enable_language(OBJCXX)
    find_library(COREAUDIO_LIBRARY CoreAudio REQUIRED)
    find_library(IOUSBHOST_LIBRARY IOUSBHost REQUIRED)
    find_library(IOKIT_LIBRARY IOKit REQUIRED)
    find_library(COREFOUNDATION_LIBRARY CoreFoundation REQUIRED)
    find_library(FOUNDATION_LIBRARY Foundation REQUIRED)
endif()

# CHRONOPULSE_VERSION is read before project() so all platform metadata and
# packaging use the same value.
message(STATUS "ChronoPulse version: ${CHRONOPULSE_VERSION}")

#DP REMOVED NOT NEED IN THIS VERSION
#IF(WIN32)
#add_library(fftw SHARED IMPORTED)
#set_property(TARGET fftw PROPERTY IMPORTED_LOCATION "${CMAKE_CURRENT_SOURCE_DIR}/fftw/libfftw3f-3.dll")
#set_property(TARGET fftw PROPERTY IMPORTED_IMPLIB "${CMAKE_CURRENT_SOURCE_DIR}/fftw/libfftw3f-3.lib")
#ENDIF()
#DP-END

set(PROJECT_SOURCES
    Main.cpp
    MainWindow.cpp
    MainWindowResize.cpp
    MainWindow.h
    MainWindow.ui
    VisibleTabsSettingsWidget.h
    VisibleTabsSettingsWidget.cpp
)

if(${QT_VERSION_MAJOR} GREATER_EQUAL 6)
    qt_add_executable(ChronoPulse
        MANUAL_FINALIZATION
        ${PROJECT_SOURCES}
        AudioWorker.h
        AudioWorker.cpp
        SystemSleepInhibitor.h
        SystemSleepInhibitor.cpp
        AudioCalibrationPolicy.h
        AudioCalibrationPolicy.cpp
        AudioCalibrationPresentation.h
        AudioCalibrationPresentation.cpp
        AudioCalibrationSerialization.h
        AudioCalibrationSerialization.cpp
        AudioCalibrationUnits.h
        AudioCalibrationComparison.h
        AudioCalibrationComparison.cpp
        AudioCalibrationGradeTracker.h
        AudioCalibrationGradeTracker.cpp
        AudioCalibrationRecord.h
        AudioCalibrationRecordValidation.h
        AudioCalibrationRecordValidation.cpp
        AudioCalibrationStore.h
        AudioCalibrationStore.cpp
        AudioCalibrationWidget.h
        AudioCalibrationWidget.cpp
        AudioCalibrationWidget.ui
        AudioCalibrationHistoryDialog.h
        AudioCalibrationHistoryDialog.cpp
        AudioCalibrationHistoryDialog.ui
        AudioCalibrationController.h
        AudioCalibrationController.cpp
        AudioClockCalibrationTypes.h
        AudioClockCalibrationEstimator.h
        AudioClockCalibrationEstimator.cpp
        AudioFrameTimeline.h
        AudioFrameTimeline.cpp
        AudioCapturePointQueue.h
        AudioCallbackCapture.h
        AudioCallbackCapture.cpp
        SntpProviderIdentity.h
        SntpProviderIdentity.cpp
        SntpProviderConfiguration.h
        SntpProviderConfiguration.cpp
        SntpClient.h
        SntpClient.cpp
        AudioClockCalibrationWorker.h
        AudioClockCalibrationWorker.cpp
        AudioOutputEngine.h
        AudioOutputEngine.cpp
        ElectricalNoiseFilter.h
        ElectricalNoiseFilter.cpp
        SharedAudio.h
        PlaybackWorker.h
        PlaybackWorker.cpp
        WaveHeader.h
        WavStreamWriter.h
        WavStreamWriter.cpp
        RecordingCalibrationSidecar.h
        RecordingCalibrationSidecar.cpp
        PlaybackCalibrationWidget.h
        PlaybackCalibrationWidget.cpp
        PlaybackCalibrationWidget.ui
        SimWorker.cpp
        SimWorker.h
        Splash.qrc
        LinuxAudio.cpp
        LinuxAudio.h
        EventScopeTicker.h
        EventScopeTicker.cpp
        TimeGrapher/Bph.cpp
        TimeGrapher/Detector.cpp
        TimeGrapher/Dsp.cpp
        TimeGrapher/Timegrapher.cpp
        TimeGrapher/Bph.h
        TimeGrapher/Detector.h
        TimeGrapher/Dsp.h
        TimeGrapher/Timegrapher.h
        EventScopeTickerFixed.h
        EventScopeTickerFixed.cpp
        QCustomPlot/qcustomplot.cpp
        QCustomPlot/qcustomplot.h
        SoundScope/SoundScopeRenderer.cpp
        SoundScope/SoundScopeRenderer.h
        SoundScope/SoundScopeWidget.h
        SoundScope/SoundScopeWidget.cpp
        BeatScope/BeatScopeBuilder.h
        BeatScope/BeatScopeQImageWidget.h
        BeatScope/BeatScopeTimegrapherAdapter.h
        BeatScope/BeatScopeTypes.h
        BeatScope/BeatScopeBuilder.cpp
        BeatScope/BeatScopeQImageWidget.cpp
        BeatScope/BeatScopeTimegrapherAdapter.cpp
        Splash/VideoSplashScreen.h
        Splash/VideoSplashScreen.cpp
        AdvEventScope/AdvancedEventScopeTypes.h
        AdvEventScope/AdvancedEventScopeMath.h
        AdvEventScope/AdvancedEventScopeBuilder.h
        AdvEventScope/AdvancedEventScopeRenderer.h
        AdvEventScope/AdvancedEventScopeQImageWidget.h
        AdvEventScope/AdvancedEventScopeTimegrapherAdapter.h
        AdvEventScope/AdvancedEventScopeBuilder.cpp
        AdvEventScope/AdvancedEventScopeRenderer.cpp
        AdvEventScope/AdvancedEventScopeQImageWidget.cpp
        AdvEventScope/AdvancedEventScopeTimegrapherAdapter.cpp
        Theme/ChronoPulsePlotStyle.h
        Theme/ChronoPulseTheme.h
        Theme/ChronoPulsePlotStyle.cpp
        Theme/ChronoPulseTheme.cpp
        Theme/ChronoPulseThemeResources.qrc
        BeatScope/ChronoPulseBeatScopeTheme.cpp
        BeatScope/ChronoPulseBeatScopeTheme.h
        Theme/ChronoPulseThemeColors.h
        SignalScopes/SignalScopeDisplayTypes.h
        SignalScopes/SignalScopeFourDisplayWidget.h
        SignalScopes/SignalScopeFourQImageAdapter.h
        SignalScopes/SignalScopeAutoScale.h
        SignalScopes/SignalScopeQImageWidget.h
        SignalScopes/SignalScopeTimegrapherFourQImageAdapter.h
        SignalScopes/SignalScopeTypes.h
        SignalScopes/SignalScopeVersion.h
        SignalScopes/StreamingSignalScopeProcessor.h
        SignalScopes/SignalScopeFourDisplayWidget.cpp
        SignalScopes/SignalScopeFourQImageAdapter.cpp
        SignalScopes/SignalScopeQImageWidget.cpp
        SignalScopes/SignalScopeTimegrapherFourQImageAdapter.cpp
        SignalScopes/StreamingSignalScopeProcessor.cpp
        AppleAudio.h
        AppleAudio.cpp
        AppleCm108UsbControl.h
        AppleCm108Uac1Protocol.h
        WindowsAudioApi.cpp
        WindowsAudioQtController.cpp
        WindowsAudioApi.h
        WindowsAudioQtController.h
        WindowsAudioTypes.h
        ChronoAnalytics.h
        ChronoAnalytics.cpp
        DeviationDisplayModel.h
        DeviationDisplayModel.cpp
        WatchRecords/WatchDatabase.h
        WatchRecords/ProvisionalTraceSchema.h
        WatchRecords/WatchDatabase.cpp
        PowerReserve/PowerReserveStorage.cpp
        WatchRecords/WatchToleranceProfile.h
        WatchRecords/WatchToleranceProfile.cpp
        WatchRecords/WatchCustomParametersDialog.h
        WatchRecords/WatchCustomParametersDialog.cpp
        WatchRecords/WatchRecordsWidget.h
        WatchRecords/WatchRecordsWidget.cpp
        WatchRecords/WatchRecordsSpreadsheetExporter.h
        WatchRecords/WatchRecordsSpreadsheetExporter.cpp
        WatchRecords/WatchRecordsPdfReportExporter.h
        WatchRecords/WatchRecordsPdfReportExporter.cpp
        WatchRecords/WatchRecordsPdfReportModel.h
        WatchRecords/WatchRecordsPdfReportModel.cpp
        WatchRecords/WatchRecordsPdfPowerReserve.h
        WatchRecords/WatchRecordsPdfPowerReserve.cpp
        PowerReserve/PowerReserveReportPolicy.h
        PowerReserve/PowerReserveRecordAccessState.h
        WatchRecords/WatchRecordsPdfReportCharts.h
        WatchRecords/WatchRecordsPdfReportCharts.cpp
        WatchAnalysis/WatchAnalysisCommon.h
        WatchAnalysis/TraceDecimator.h
        WatchAnalysis/TraceSmoother.h
        WatchAnalysis/WatchTraceReduction.h
        WatchAnalysis/PositionSetDefinition.h
        WatchAnalysis/PositionPresentation.h
        WatchAnalysis/TraceViewport.h
        WatchAnalysis/TraceNavigationWidget.h
        WatchAnalysis/TraceNavigationWidget.cpp
        WatchAnalysis/TraceLoader.cpp
        WatchAnalysis/TraceLoader.h
        WatchAnalysis/TracePyramid.h
        WatchAnalysis/TraceSegments.h
        WatchAnalysis/MeasurementAdmission.h
        WatchAnalysis/StyledTrace.h
        WatchAnalysis/TraceWindowCache.h
        WatchRecords/WatchTraceData.cpp
        WatchRecords/TraceSourceQuery.h
        WatchAnalysis/WatchAnalysisCommon.cpp
        WatchAnalysis/RadarRatePlotWidget.h
        WatchAnalysis/RadarRatePlotWidget.cpp
        WatchAnalysis/RadarRatePlotGeometry.h
        WatchAnalysis/RadarRatePlotGeometry.cpp
        WatchAnalysis/RadarDisplayWidget.h
        WatchAnalysis/RadarDisplayWidget.cpp
        WatchAnalysis/RegPinsPlotWidget.h
        WatchAnalysis/RegPinsPlotWidget.cpp
        WatchAnalysis/RegPinsWidget.h
        WatchAnalysis/RegPinsWidget.cpp
        WatchAnalysis/DialPositionTraceWidget.h
        WatchAnalysis/DialPositionTraceWidget.cpp
        WatchAnalysis/TotalTraceWidget.h
        WatchAnalysis/TotalTraceWidget.cpp
        TourbillonPolar/TourbillonPolarConfigPolicy.h
        TourbillonPolar/TourbillonPolarModel.h
        TourbillonPolar/TourbillonPolarModel.cpp
        TourbillonPolar/TourbillonPolarPositions.h
        TourbillonPolar/TourbillonPolarPlotRenderer.h
        TourbillonPolar/TourbillonPolarPlotRenderer.cpp
        TourbillonPolar/TourbillonPolarPlotWidget.h
        TourbillonPolar/TourbillonPolarPlotWidget.cpp
        TourbillonPolar/TourbillonPolarWidget.h
        TourbillonPolar/TourbillonPolarWidget.cpp
        TourbillonPolar/TourbillonRunHistoryDialog.h
        TourbillonPolar/TourbillonRunHistoryDialog.cpp
        Isochronism/IsochronismModel.h
        Isochronism/IsochronismModel.cpp
        Isochronism/IsochronismCurveAggregator.h
        Isochronism/IsochronismCurveAggregator.cpp
        Isochronism/IsochronismPlotData.h
        Isochronism/IsochronismPlotData.cpp
        Isochronism/IsochronismPlotWidget.h
        Isochronism/IsochronismPlotWidget.cpp
        Isochronism/IsochronismTestHistoryDialog.h
        Isochronism/IsochronismTestHistoryDialog.cpp
        Isochronism/IsochronismWidget.h
        Isochronism/IsochronismWidget.cpp
        PowerReserve/PowerReserveModel.h
        PowerReserve/PowerReserveModel.cpp
        PowerReserve/PowerReserveData.h
        PowerReserve/PowerReserveController.h
        PowerReserve/PowerReserveController.cpp
        PowerReserve/PowerReserveIo.h
        PowerReserve/PowerReserveIo.cpp
        PowerReserve/PowerReserveWidget.h
        PowerReserve/PowerReserveWidget.cpp
        MovementType.h
        ChronoPulseVersion
        Icons.qrc
        TgwSynth.cpp
        TgwSynth.h
        LimitedPopupComboBox.h
        WatchAnalysis/PositionCharacteristicCalculator.cpp
        WatchAnalysis/PositionCharacteristicCalculator.h
        MicrophoneControl.h
    )
# Define target properties for Android with Qt 6 as:
#    set_property(TARGET ChronoPulse APPEND PROPERTY QT_ANDROID_PACKAGE_SOURCE_DIR
#                 ${CMAKE_CURRENT_SOURCE_DIR}/android)
# For more information, see https://doc.qt.io/qt-6/qt-add-executable.html#target-creation
endif()
if(NOT WIN32)
    set_source_files_properties(
        WindowsAudioQtController.h 
        PROPERTIES SKIP_AUTOMOC ON
    )
endif()
set(CHRONOPULSE_ICON_ROOT
    "${CMAKE_CURRENT_SOURCE_DIR}/Icons")

if(WIN32)
    set(CHRONOPULSE_WINDOWS_RESOURCE
        "${CHRONOPULSE_ICON_ROOT}/windows/app_icon.rc"
    )

    # CMake leaves unspecified trailing project-version components empty.
    # For example, project(VERSION 9.0) produces an empty PATCH value, but the
    # Windows VERSIONINFO grammar requires four numeric components. Normalize
    # every missing component to zero before configuring the resource file.
    set(CHRONOPULSE_WIN_VERSION_MAJOR "${PROJECT_VERSION_MAJOR}")
    set(CHRONOPULSE_WIN_VERSION_MINOR "${PROJECT_VERSION_MINOR}")
    set(CHRONOPULSE_WIN_VERSION_PATCH "${PROJECT_VERSION_PATCH}")
    set(CHRONOPULSE_WIN_VERSION_TWEAK "${PROJECT_VERSION_TWEAK}")

    foreach(_component MAJOR MINOR PATCH TWEAK)
        if("${CHRONOPULSE_WIN_VERSION_${_component}}" STREQUAL "")
            set(CHRONOPULSE_WIN_VERSION_${_component} 0)
        endif()
    endforeach()

    # Add standard Windows File Explorer version metadata in addition to the
    # existing multi-size application icon.
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/Packaging/Windows/ChronoPulseVersion.rc.in"
        "${CMAKE_CURRENT_BINARY_DIR}/ChronoPulseVersion.rc"
        @ONLY
    )

    target_sources(ChronoPulse PRIVATE
        "${CHRONOPULSE_WINDOWS_RESOURCE}"
        "${CMAKE_CURRENT_BINARY_DIR}/ChronoPulseVersion.rc"
    )

    message(STATUS
        "Windows icon resource: ${CHRONOPULSE_WINDOWS_RESOURCE}"
    )
endif()
if(APPLE)
    set(CHRONOPULSE_MAC_ICON
        "${CHRONOPULSE_ICON_ROOT}/macos/ChronoPulse_AppIcon.icns"
    )

    set_source_files_properties(
        "${CHRONOPULSE_MAC_ICON}"
        PROPERTIES
            MACOSX_PACKAGE_LOCATION "Resources"
    )

    target_sources(ChronoPulse PRIVATE
        "${CHRONOPULSE_MAC_ICON}"
        AppleCm108UsbControl.mm
    )

    # Keep all bundle metadata in one place. Signing is intentionally handled
    # only by Packaging/macOS/build_macos_ifw_installer.sh after macdeployqt
    # has copied the final Qt frameworks and plugins into the application.
    set_target_properties(ChronoPulse PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST
            "${CMAKE_CURRENT_SOURCE_DIR}/Packaging/macOS/ChronoPulseInfo.plist.in"
        MACOSX_BUNDLE_BUNDLE_NAME "ChronoPulse"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.chronopulse.app"
        MACOSX_BUNDLE_ICON_FILE "ChronoPulse_AppIcon.icns"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_COPYRIGHT "Copyright © 2026 ChronoPulse"
    )
endif()
if(UNIX AND NOT APPLE)
    message(STATUS "Installing Linux desktop files and icons")

    # A packaged build keeps the real executable under /opt/chronopulse and
    # installs a small launcher into /usr/bin.  A normal Linux install can
    # continue launching the executable directly from CMAKE_INSTALL_BINDIR.
    if(CHRONOPULSE_SELF_CONTAINED_LINUX_DEB)
        set(CHRONOPULSE_DESKTOP_EXEC "chronopulse")
    else()
        set(CHRONOPULSE_DESKTOP_EXEC "ChronoPulse")
    endif()

    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/Icons/linux/chronopulse.desktop.in"
        "${CMAKE_CURRENT_BINARY_DIR}/chronopulse.desktop"
        @ONLY
    )

    install(
        FILES "${CMAKE_CURRENT_BINARY_DIR}/chronopulse.desktop"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/applications"
    )

    foreach(ICON_SIZE 16 24 32 48 64 128 256 512)
        install(
            FILES
                "${CMAKE_CURRENT_SOURCE_DIR}/Icons/linux/hicolor/${ICON_SIZE}x${ICON_SIZE}/apps/chronopulse.png"
            DESTINATION
                "${CMAKE_INSTALL_DATADIR}/icons/hicolor/${ICON_SIZE}x${ICON_SIZE}/apps"
        )
    endforeach()

    if(CHRONOPULSE_SELF_CONTAINED_LINUX_DEB)
        install(
            PROGRAMS
                "${CMAKE_CURRENT_SOURCE_DIR}/Packaging/Linux/chronopulse"
            DESTINATION "usr/bin"
        )
    endif()
endif()

target_include_directories(ChronoPulse PRIVATE SoundScope)
target_include_directories(ChronoPulse PRIVATE BeatScope)
target_include_directories(ChronoPulse PRIVATE TimeGrapher)
target_include_directories(ChronoPulse PRIVATE QCustomPlot)
target_include_directories(ChronoPulse PRIVATE Splash)
target_include_directories(ChronoPulse PRIVATE AdvEventScope)
target_include_directories(ChronoPulse PRIVATE SignalScopes)
target_include_directories(ChronoPulse PRIVATE Theme)
target_include_directories(ChronoPulse PRIVATE WatchRecords)
target_include_directories(ChronoPulse PRIVATE WatchAnalysis)
target_include_directories(ChronoPulse PRIVATE TourbillonPolar)
target_include_directories(ChronoPulse PRIVATE Isochronism)

#DP-START REMOVED NOT NEED IN THIS VERSION
#target_include_directories(ChronoPulse PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/fftw")
#DP-END

target_compile_definitions(ChronoPulse PRIVATE
    CHRONOPULSE_SPLASH_VERSION="${CHRONOPULSE_VERSION}"
    CHRONOPULSE_APP_VERSION="${CHRONOPULSE_VERSION}"
)


target_link_libraries(ChronoPulse PRIVATE Qt${QT_VERSION_MAJOR}::Core)
target_link_libraries(ChronoPulse PRIVATE Qt${QT_VERSION_MAJOR}::Widgets)
target_link_libraries(ChronoPulse PRIVATE Qt${QT_VERSION_MAJOR}::Sql
    Qt${QT_VERSION_MAJOR}::Network)
target_link_libraries(ChronoPulse PRIVATE Qt${QT_VERSION_MAJOR}::PrintSupport)
target_link_libraries(ChronoPulse PRIVATE Qt${QT_VERSION_MAJOR}::Multimedia)
target_link_libraries(ChronoPulse PRIVATE Qt${QT_VERSION_MAJOR}::MultimediaWidgets)
if(APPLE)
    target_link_libraries(ChronoPulse PRIVATE
        ${COREAUDIO_LIBRARY}
        ${IOUSBHOST_LIBRARY}
        ${IOKIT_LIBRARY}
        ${COREFOUNDATION_LIBRARY}
        ${FOUNDATION_LIBRARY}
    )
endif()

IF(WIN32)
#DP REMOVED NOT NEED IN THIS VERSION
#target_link_libraries(ChronoPulse PRIVATE fftw)
#DP-END
target_link_libraries(ChronoPulse PRIVATE winmm)
target_link_libraries(ChronoPulse PRIVATE Ole32)
target_link_libraries(ChronoPulse PRIVATE Uuid)
target_link_libraries(ChronoPulse PRIVATE Propsys)
ELSEIF(UNIX AND NOT APPLE)
target_link_libraries(ChronoPulse PRIVATE asound)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(ChronoPulse PRIVATE Qt${QT_VERSION_MAJOR}::DBus)
endif()
#DP REMOVED NOT NEED IN THIS VERSION
#target_link_libraries(ChronoPulse PRIVATE fftw3f)
#DP-END
ELSE()

ENDIF()

# Hide the console window for GUI builds. macOS bundle metadata is configured
# once in the APPLE block above to avoid duplicate or conflicting properties.
set_target_properties(ChronoPulse PROPERTIES
    WIN32_EXECUTABLE TRUE
)

if(CHRONOPULSE_SELF_CONTAINED_LINUX_DEB)
    # Allow the executable in /opt/chronopulse/bin to locate the private Qt
    # runtime in /opt/chronopulse/lib without global linker configuration.
    set_target_properties(ChronoPulse PROPERTIES
        INSTALL_RPATH "$ORIGIN/../lib"
        BUILD_WITH_INSTALL_RPATH OFF
    )
endif()

install(TARGETS ChronoPulse
    BUNDLE DESTINATION .
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

if(QT_VERSION_MAJOR EQUAL 6)
    qt_finalize_executable(ChronoPulse)
endif()

# ---------------------------------------------------------------------------
# Windows MAX_PATH guard
# ---------------------------------------------------------------------------
# Windows limits most toolchain file operations to 260 characters. The longest
# path this project generates is the AUTOGEN moc object for the test target with
# the longest name:
#
#   <build>\CMakeFiles\<target>.dir\<32-char AUTOGEN hash>\mocs_compilation.cpp.obj.d
#
# When that overflows, the compiler parses the source successfully and then
# fails to create its dependency file, reporting "No such file or directory"
# against an unrelated source line. That message points nowhere near the real
# cause, so the condition is detected here instead and reported plainly.
#
# The AUTOGEN hash directory is generated by CMake and cannot be shortened, so
# the only practical remedy is a shorter source or build directory. Renaming
# targets would trade self-documenting names for a small, fragile saving.
set(CHRONOPULSE_WINDOWS_MAX_PATH 260)

# Separator, 32-character AUTOGEN hash directory, separator, and the file name
# mocs_compilation.cpp.obj.d: 1 + 32 + 1 + 26 characters.
set(CHRONOPULSE_AUTOGEN_PATH_OVERHEAD 60)

if(WIN32)
    set(_longest_target_name "")
    foreach(_target
            ChronoPulseCalibrationNumericalTests
            ChronoPulseCustomWatchParametersTests
            ChronoPulseDeviationNumericalTests
            ChronoPulseIsochronismCurveAggregatorTests
            ChronoPulseElectricalNoiseFilterTests
            ChronoPulseIsochronismPersistenceTests
            ChronoPulsePowerReserveReportPolicyTests
            ChronoPulsePowerReserveRecordAccessTests
            ChronoPulsePowerReserveReportTests
            ChronoPulsePdfReportChartsTests)
        string(LENGTH "${_target}" _target_length)
        string(LENGTH "${_longest_target_name}" _longest_length)
        if(_target_length GREATER _longest_length)
            set(_longest_target_name "${_target}")
        endif()
    endforeach()

    string(LENGTH "${CMAKE_BINARY_DIR}/CMakeFiles/${_longest_target_name}.dir"
           _worst_case_prefix_length)
    math(EXPR _worst_case_path_length
         "${_worst_case_prefix_length} + ${CHRONOPULSE_AUTOGEN_PATH_OVERHEAD}")

    if(_worst_case_path_length GREATER CHRONOPULSE_WINDOWS_MAX_PATH)
        math(EXPR _excess
             "${_worst_case_path_length} - ${CHRONOPULSE_WINDOWS_MAX_PATH}")
        message(WARNING
            "Build directory is too deep for Windows MAX_PATH. The longest "
            "generated path is about ${_worst_case_path_length} characters, "
            "which exceeds the ${CHRONOPULSE_WINDOWS_MAX_PATH} character limit "
            "by ${_excess}. Test targets will fail to build with a misleading "
            "'No such file or directory' error naming mocs_compilation.cpp. "
            "Move the project to a shorter path such as C:/cp and delete the "
            "existing build directory, because CMakeCache.txt stores absolute "
            "paths.")
    endif()
endif()

# ---------------------------------------------------------------------------
# Deterministic calibration numerical tests
# ---------------------------------------------------------------------------
# These tests use only Qt Core and the pure numerical/timeline collaborators.
# They are built with normal developer and package builds so interface and math
# regressions are caught before an installer is produced. CTest runs them with:
#   ctest --test-dir <build-directory> --output-on-failure
if(BUILD_TESTING)
    # This ownership test deliberately uses a fake backend: CTest must not
    # change the build machine's power policy or require a desktop session.
    add_executable(ChronoPulseSystemSleepInhibitorTests
        Tests/SystemSleepInhibitorTests.cpp SystemSleepInhibitor.h)
    set_target_properties(ChronoPulseSystemSleepInhibitorTests PROPERTIES
        AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
    target_include_directories(ChronoPulseSystemSleepInhibitorTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(ChronoPulseSystemSleepInhibitorTests PRIVATE cxx_std_17)
    add_test(NAME ChronoPulseSystemSleepInhibitorTests
        COMMAND ChronoPulseSystemSleepInhibitorTests)

    add_executable(ChronoPulseCalibrationNumericalTests
        Tests/CalibrationNumericalTests.cpp
        AudioClockCalibrationEstimator.h
        AudioClockCalibrationEstimator.cpp
        AudioClockCalibrationTypes.h
        AudioCalibrationPolicy.h
        AudioCalibrationPolicy.cpp
        AudioCalibrationSerialization.h
        AudioCalibrationSerialization.cpp
        AudioCalibrationUnits.h
        AudioCalibrationComparison.h
        AudioCalibrationComparison.cpp
        AudioCalibrationRecordValidation.h
        AudioCalibrationRecordValidation.cpp
        AudioCalibrationGradeTracker.h
        AudioCalibrationGradeTracker.cpp
        SntpProviderIdentity.h
        SntpProviderIdentity.cpp
        SntpProviderConfiguration.h
        SntpProviderConfiguration.cpp
        RecordingCalibrationSidecar.h
        RecordingCalibrationSidecar.cpp
        AudioFrameTimeline.h
        AudioFrameTimeline.cpp
        AudioCapturePointQueue.h
        AudioCallbackCapture.h
        AudioCallbackCapture.cpp
    )
    target_include_directories(ChronoPulseCalibrationNumericalTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(ChronoPulseCalibrationNumericalTests PRIVATE
        Qt${QT_VERSION_MAJOR}::Core
        Qt${QT_VERSION_MAJOR}::Network)
    target_compile_features(ChronoPulseCalibrationNumericalTests PRIVATE
        cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulseCalibrationNumericalTests PRIVATE
            /W4)
    else()
        target_compile_options(ChronoPulseCalibrationNumericalTests PRIVATE
            -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME CalibrationNumericalTests
             COMMAND ChronoPulseCalibrationNumericalTests)

    # Custom watch parameters exercise the schema-44-to-49 database path and the
    # shared tolerance policy without requiring the application UI. The test
    # covers validation, transactional save/load, type changes, search
    # hydration, and foreign-key cleanup of per-watch Custom parameters.
    add_executable(ChronoPulseCustomWatchParametersTests
        Tests/CustomWatchParametersTests.cpp
        TourbillonPolar/TourbillonPolarConfigPolicy.h
        TourbillonPolar/TourbillonPolarPositions.h
        WatchRecords/WatchDatabase.h
        WatchRecords/WatchDatabase.cpp
        PowerReserve/PowerReserveStorage.cpp
        Isochronism/IsochronismModel.h
        Isochronism/IsochronismModel.cpp
        Isochronism/IsochronismCurveAggregator.h
        Isochronism/IsochronismCurveAggregator.cpp
        WatchRecords/WatchToleranceProfile.h
        WatchRecords/WatchToleranceProfile.cpp
    )
    target_include_directories(ChronoPulseCustomWatchParametersTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(ChronoPulseCustomWatchParametersTests PRIVATE
        Qt${QT_VERSION_MAJOR}::Core
        Qt${QT_VERSION_MAJOR}::Sql)
    target_compile_features(ChronoPulseCustomWatchParametersTests PRIVATE
        cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulseCustomWatchParametersTests PRIVATE
            /W4)
    else()
        target_compile_options(ChronoPulseCustomWatchParametersTests PRIVATE
            -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME CustomWatchParametersTests
             COMMAND ChronoPulseCustomWatchParametersTests)

    add_executable(ChronoPulseElectricalNoiseFilterTests
        Tests/ElectricalNoiseFilterTests.cpp
        ElectricalNoiseFilter.h
        ElectricalNoiseFilter.cpp
    )
    target_include_directories(ChronoPulseElectricalNoiseFilterTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(ChronoPulseElectricalNoiseFilterTests PRIVATE
        cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulseElectricalNoiseFilterTests PRIVATE
            /W4)
    else()
        target_compile_options(ChronoPulseElectricalNoiseFilterTests PRIVATE
            -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME ElectricalNoiseFilterTests
             COMMAND ChronoPulseElectricalNoiseFilterTests)

    # Pure C++ contract test for the CM108 USB Audio Class 1.0 request
    # encoding. It runs on every platform and does not require a CM108 or
    # macOS, so accidental selector/index/dB-format changes are caught before
    # the Objective-C++ transport is exercised on hardware.
    add_executable(ChronoPulseCm108UsbProtocolTests
        Tests/Cm108UsbProtocolTests.cpp
        AppleCm108Uac1Protocol.h
    )
    target_include_directories(ChronoPulseCm108UsbProtocolTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(ChronoPulseCm108UsbProtocolTests PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulseCm108UsbProtocolTests PRIVATE /W4)
    else()
        target_compile_options(ChronoPulseCm108UsbProtocolTests PRIVATE
            -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME Cm108UsbProtocolTests COMMAND ChronoPulseCm108UsbProtocolTests)

    # Signal Scope vertical auto scaling is deliberately Qt-independent so
    # the Advanced Event Scope-style peak tracking, headroom, hysteresis, and
    # uncapped expansion can be regression-tested on every build platform.
    add_executable(ChronoPulseSignalScopeAutoScaleTests
        Tests/SignalScopeAutoScaleTests.cpp
        SignalScopes/SignalScopeAutoScale.h
    )
    target_include_directories(ChronoPulseSignalScopeAutoScaleTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(ChronoPulseSignalScopeAutoScaleTests PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulseSignalScopeAutoScaleTests PRIVATE /W4)
    else()
        target_compile_options(ChronoPulseSignalScopeAutoScaleTests PRIVATE
            -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME SignalScopeAutoScaleTests
             COMMAND ChronoPulseSignalScopeAutoScaleTests)

    # Deviation statistics and display-bar construction are pure C++ so their
    # exact numerical behavior can be verified independently of QCustomPlot.
    add_executable(ChronoPulseDeviationNumericalTests
        Tests/DeviationNumericalTests.cpp
        ChronoAnalytics.h
        ChronoAnalytics.cpp
        DeviationDisplayModel.h
        DeviationDisplayModel.cpp
    )
    target_include_directories(ChronoPulseDeviationNumericalTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(ChronoPulseDeviationNumericalTests PRIVATE
        cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulseDeviationNumericalTests PRIVATE
            /W4)
    else()
        target_compile_options(ChronoPulseDeviationNumericalTests PRIVATE
            -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME DeviationNumericalTests
             COMMAND ChronoPulseDeviationNumericalTests)

    add_executable(ChronoPulsePdfReportModelTests
        Tests/PdfReportModelTests.cpp
        WatchRecords/WatchRecordsPdfReportModel.h
        WatchRecords/WatchRecordsPdfReportModel.cpp
        WatchAnalysis/PositionCharacteristicCalculator.h
        WatchAnalysis/PositionCharacteristicCalculator.cpp
    )
    # The report model shares public headers with the application target. Those
    # headers intentionally use module-local includes such as
    # `#include "WatchDatabase.h"`, so the test target must expose the same
    # WatchRecords and WatchAnalysis include roots as the application.
    target_include_directories(ChronoPulsePdfReportModelTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/WatchRecords"
        "${CMAKE_CURRENT_SOURCE_DIR}/WatchAnalysis")
    target_link_libraries(ChronoPulsePdfReportModelTests PRIVATE
        Qt${QT_VERSION_MAJOR}::Core
        Qt${QT_VERSION_MAJOR}::Sql)
    target_compile_features(ChronoPulsePdfReportModelTests PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulsePdfReportModelTests PRIVATE /W4)
    else()
        target_compile_options(ChronoPulsePdfReportModelTests PRIVATE
            -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME PdfReportModelTests COMMAND ChronoPulsePdfReportModelTests)

    add_executable(ChronoPulsePdfReportChartsTests
        Tests/PdfReportChartsTests.cpp
        WatchRecords/WatchRecordsPdfReportCharts.h
        WatchRecords/WatchRecordsPdfReportCharts.cpp
        ChronoAnalytics.h
        ChronoAnalytics.cpp
        DeviationDisplayModel.h
        DeviationDisplayModel.cpp
        WatchAnalysis/RadarRatePlotGeometry.h
        WatchAnalysis/RadarRatePlotGeometry.cpp
        Isochronism/IsochronismPlotData.h
        Isochronism/IsochronismPlotData.cpp
        Isochronism/IsochronismModel.h
        Isochronism/IsochronismModel.cpp
        Isochronism/IsochronismCurveAggregator.h
        Isochronism/IsochronismCurveAggregator.cpp
        TourbillonPolar/TourbillonPolarConfigPolicy.h
        TourbillonPolar/TourbillonPolarModel.h
        TourbillonPolar/TourbillonPolarModel.cpp
        TourbillonPolar/TourbillonPolarPlotRenderer.h
        TourbillonPolar/TourbillonPolarPlotRenderer.cpp
    )
    target_include_directories(ChronoPulsePdfReportChartsTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/WatchRecords"
        "${CMAKE_CURRENT_SOURCE_DIR}/WatchAnalysis"
        "${CMAKE_CURRENT_SOURCE_DIR}/TourbillonPolar")
    target_link_libraries(ChronoPulsePdfReportChartsTests PRIVATE
        Qt${QT_VERSION_MAJOR}::Core
        Qt${QT_VERSION_MAJOR}::Widgets
        Qt${QT_VERSION_MAJOR}::Sql)
    target_compile_features(ChronoPulsePdfReportChartsTests PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulsePdfReportChartsTests PRIVATE /W4)
    else()
        target_compile_options(ChronoPulsePdfReportChartsTests PRIVATE
            -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME PdfReportChartsTests COMMAND ChronoPulsePdfReportChartsTests)
    set_tests_properties(PdfReportChartsTests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # Tourbillon Polar cage-phase math is pure C++. Keeping the model free of
    # Qt makes its beat-derived phase, CW/CCW mapping, cardinal averages, and
    # exact mechanical-rotation completion deterministic on every platform.
    add_executable(ChronoPulseTourbillonPolarModelTests
        Tests/TourbillonPolarModelTests.cpp
        TourbillonPolar/TourbillonPolarConfigPolicy.h
        TourbillonPolar/TourbillonPolarModel.h
        TourbillonPolar/TourbillonPolarModel.cpp
    )
    target_include_directories(ChronoPulseTourbillonPolarModelTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/TourbillonPolar")
    target_compile_features(ChronoPulseTourbillonPolarModelTests PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulseTourbillonPolarModelTests PRIVATE /W4)
    else()
        target_compile_options(ChronoPulseTourbillonPolarModelTests PRIVATE
            -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME TourbillonPolarModelTests
             COMMAND ChronoPulseTourbillonPolarModelTests)

    # SQLite integration tests cover the schema-46 -> 49 migration, typed
    # Movement Type persistence, Standard/Tourbillon/Standard transitions,
    # lazy history/sample loading, persistence-boundary validation, explicit
    # run deletion, append-only Polar history, and watch-delete cascades.
    add_executable(ChronoPulseTourbillonPersistenceTests
        Tests/TourbillonPersistenceTests.cpp
        MovementType.h
        TourbillonPolar/TourbillonPolarConfigPolicy.h
        TourbillonPolar/TourbillonPolarPositions.h
        WatchRecords/WatchDatabase.h
        WatchRecords/WatchDatabase.cpp
        PowerReserve/PowerReserveStorage.cpp
        Isochronism/IsochronismModel.h
        Isochronism/IsochronismModel.cpp
        Isochronism/IsochronismCurveAggregator.h
        Isochronism/IsochronismCurveAggregator.cpp
        WatchRecords/WatchToleranceProfile.h
        WatchRecords/WatchToleranceProfile.cpp
    )
    target_include_directories(ChronoPulseTourbillonPersistenceTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/WatchRecords")
    target_link_libraries(ChronoPulseTourbillonPersistenceTests PRIVATE
        Qt${QT_VERSION_MAJOR}::Core
        Qt${QT_VERSION_MAJOR}::Sql)
    target_compile_features(ChronoPulseTourbillonPersistenceTests PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulseTourbillonPersistenceTests PRIVATE /W4)
    else()
        target_compile_options(ChronoPulseTourbillonPersistenceTests PRIVATE
            -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME TourbillonPersistenceTests
             COMMAND ChronoPulseTourbillonPersistenceTests)

    add_executable(ChronoPulsePowerReserveBphChangeTests
        Tests/PowerReserveBphChangeTests.cpp
        PowerReserve/PowerReserveModel.cpp
        ChronoAnalytics.cpp
        TimeGrapher/Timegrapher.cpp
        TimeGrapher/Detector.cpp
        TimeGrapher/Bph.cpp
        TimeGrapher/Dsp.cpp)
    target_include_directories(ChronoPulsePowerReserveBphChangeTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(ChronoPulsePowerReserveBphChangeTests PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulsePowerReserveBphChangeTests PRIVATE /W4)
    else()
        target_compile_options(ChronoPulsePowerReserveBphChangeTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME PowerReserveBphChangeTests COMMAND ChronoPulsePowerReserveBphChangeTests)

    add_executable(ChronoPulsePowerReserveRecordAccessTests
        Tests/PowerReserveRecordAccessTests.cpp)
    target_include_directories(ChronoPulsePowerReserveRecordAccessTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(ChronoPulsePowerReserveRecordAccessTests PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulsePowerReserveRecordAccessTests PRIVATE /W4)
    else()
        target_compile_options(ChronoPulsePowerReserveRecordAccessTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME PowerReserveRecordAccessTests COMMAND ChronoPulsePowerReserveRecordAccessTests)

    add_executable(ChronoPulsePowerReserveReportPolicyTests
        Tests/PowerReserveReportPolicyTests.cpp)
    target_include_directories(ChronoPulsePowerReserveReportPolicyTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(ChronoPulsePowerReserveReportPolicyTests PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulsePowerReserveReportPolicyTests PRIVATE /W4)
    else()
        target_compile_options(ChronoPulsePowerReserveReportPolicyTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME PowerReserveReportPolicyTests COMMAND ChronoPulsePowerReserveReportPolicyTests)

    # Exercise the actual exporter, including Power Reserve-only/no-signal
    # watches. An optional command-line directory retains PDF layout fixtures.
    add_executable(ChronoPulsePowerReserveReportTests
        Tests/PowerReserveReportTests.cpp
        WatchRecords/WatchRecordsPdfPowerReserve.cpp
        WatchRecords/WatchRecordsPdfReportExporter.cpp
        WatchRecords/WatchRecordsPdfReportModel.cpp
        WatchRecords/WatchRecordsPdfReportCharts.cpp
        WatchRecords/WatchDatabase.cpp
        WatchRecords/WatchToleranceProfile.cpp
        PowerReserve/PowerReserveStorage.cpp
        WatchAnalysis/PositionCharacteristicCalculator.cpp
        WatchAnalysis/RadarRatePlotGeometry.cpp
        ChronoAnalytics.cpp
        DeviationDisplayModel.cpp
        Isochronism/IsochronismModel.cpp
        Isochronism/IsochronismCurveAggregator.cpp
        Isochronism/IsochronismPlotData.cpp
        TourbillonPolar/TourbillonPolarModel.cpp
        TourbillonPolar/TourbillonPolarPlotRenderer.cpp)
    target_include_directories(ChronoPulsePowerReserveReportTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/WatchRecords"
        "${CMAKE_CURRENT_SOURCE_DIR}/WatchAnalysis"
        "${CMAKE_CURRENT_SOURCE_DIR}/TourbillonPolar")
    target_link_libraries(ChronoPulsePowerReserveReportTests PRIVATE
        Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets
        Qt${QT_VERSION_MAJOR}::Sql Qt${QT_VERSION_MAJOR}::PrintSupport)
    target_compile_features(ChronoPulsePowerReserveReportTests PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulsePowerReserveReportTests PRIVATE /W4)
    else()
        target_compile_options(ChronoPulsePowerReserveReportTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME PowerReserveReportTests COMMAND ChronoPulsePowerReserveReportTests)
    set_tests_properties(PowerReserveReportTests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # ISO characteristics are pure calculations. Keep their signs,
    # NIHS position membership, and partial-test behavior independently tested.
    add_executable(ChronoPulseIsochronismModelTests
        Tests/IsochronismModelTests.cpp
        Isochronism/IsochronismModel.h
        Isochronism/IsochronismModel.cpp
    )
    target_include_directories(ChronoPulseIsochronismModelTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(ChronoPulseIsochronismModelTests PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulseIsochronismModelTests PRIVATE /W4)
    else()
        target_compile_options(ChronoPulseIsochronismModelTests PRIVATE
            -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME IsochronismModelTests COMMAND ChronoPulseIsochronismModelTests)

    # Exercise the packaged icons and shared catalog against physical watch
    # orientation, ISO membership, and the crown-angle diagnostic reference.
    add_executable(ChronoPulsePositionNomenclatureTests
        Tests/PositionNomenclatureTests.cpp
        WatchAnalysis/PositionPresentation.h
        WatchAnalysis/PositionSetDefinition.h
        WatchAnalysis/PositionCharacteristicCalculator.cpp
        Isochronism/IsochronismModel.cpp
        Theme/ChronoPulseThemeResources.qrc)
    target_include_directories(ChronoPulsePositionNomenclatureTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/WatchRecords")
    target_link_libraries(ChronoPulsePositionNomenclatureTests PRIVATE
        Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Sql)
    target_compile_features(ChronoPulsePositionNomenclatureTests PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulsePositionNomenclatureTests PRIVATE /W4)
    else()
        target_compile_options(ChronoPulsePositionNomenclatureTests PRIVATE
            -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME PositionNomenclatureTests COMMAND ChronoPulsePositionNomenclatureTests)
    add_test(NAME VersionParsingTests
        COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/VersionParsingTests.cmake")

    # The live and persistence paths share one Qt-independent robust bucket
    # aggregator. Exercise its fixed timing, minimum-count, and MAD rejection
    # behavior without constructing the application UI.
    add_executable(ChronoPulseIsochronismCurveAggregatorTests
        Tests/IsochronismCurveAggregatorTests.cpp
        Isochronism/IsochronismCurveAggregator.h
        Isochronism/IsochronismCurveAggregator.cpp
    )
    target_include_directories(ChronoPulseIsochronismCurveAggregatorTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(ChronoPulseIsochronismCurveAggregatorTests PRIVATE
        cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulseIsochronismCurveAggregatorTests PRIVATE /W4)
    else()
        target_compile_options(ChronoPulseIsochronismCurveAggregatorTests PRIVATE
            -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME IsochronismCurveAggregatorTests
             COMMAND ChronoPulseIsochronismCurveAggregatorTests)

    # Trace reducers are header-only and Qt-independent. These tests verify
    # equal-duration selection, isolated extrema, metric alignment, streaming
    # database reduction, and centered physical-time smoothing.
    add_executable(ChronoPulseTraceDecimatorTests
        Tests/TraceDecimatorTests.cpp
        WatchAnalysis/TraceDecimator.h
        WatchAnalysis/TraceSmoother.h
    )
    target_include_directories(ChronoPulseTraceDecimatorTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(ChronoPulseTraceDecimatorTests PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulseTraceDecimatorTests PRIVATE /W4)
    else()
        target_compile_options(ChronoPulseTraceDecimatorTests PRIVATE
            -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME TraceDecimatorTests COMMAND ChronoPulseTraceDecimatorTests)

    add_executable(ChronoPulseTraceViewportTests
        Tests/TraceViewportTests.cpp
        WatchAnalysis/TraceViewport.h)
    target_include_directories(ChronoPulseTraceViewportTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(ChronoPulseTraceViewportTests PRIVATE cxx_std_17)
    add_test(NAME TraceViewportTests COMMAND ChronoPulseTraceViewportTests)

    # Real widgets and a temporary SQLite database exercise historical panning,
    # preset widths, raw-window detail, smoothing halos and live/save continuity.
    add_executable(ChronoPulseTraceNavigationTests
        Tests/TraceNavigationTests.cpp
        Tests/TraceLoaderTests.cpp
        Tests/ProvisionalTraceTests.cpp
        Tests/TraceSourceQueryTests.cpp
        WatchAnalysis/TraceNavigationWidget.cpp
        WatchAnalysis/TraceLoader.cpp
        WatchAnalysis/TraceLoader.h
        WatchAnalysis/TracePyramid.h
        WatchAnalysis/TraceNavigationWidget.h
        WatchRecords/TraceSourceQuery.h
        WatchAnalysis/TraceViewport.h
        WatchAnalysis/TraceWindowCache.h
        WatchAnalysis/DialPositionTraceWidget.cpp
        WatchAnalysis/DialPositionTraceWidget.h
        WatchAnalysis/TotalTraceWidget.cpp
        WatchAnalysis/TotalTraceWidget.h
        WatchAnalysis/WatchAnalysisCommon.cpp
        WatchRecords/WatchTraceData.cpp
        WatchRecords/WatchDatabase.cpp
        PowerReserve/PowerReserveStorage.cpp
        WatchRecords/WatchToleranceProfile.cpp
        Isochronism/IsochronismModel.cpp
        Isochronism/IsochronismCurveAggregator.cpp
        Theme/ChronoPulseTheme.cpp
        Theme/ChronoPulsePlotStyle.cpp
        Theme/ChronoPulseThemeResources.qrc
        QCustomPlot/qcustomplot.cpp
        QCustomPlot/qcustomplot.h)
    target_include_directories(ChronoPulseTraceNavigationTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/WatchRecords"
        "${CMAKE_CURRENT_SOURCE_DIR}/WatchAnalysis"
        "${CMAKE_CURRENT_SOURCE_DIR}/Theme"
        "${CMAKE_CURRENT_SOURCE_DIR}/QCustomPlot")
    target_compile_features(ChronoPulseTraceNavigationTests PRIVATE cxx_std_17)
    target_link_libraries(ChronoPulseTraceNavigationTests PRIVATE
        Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets
        Qt${QT_VERSION_MAJOR}::Sql Qt${QT_VERSION_MAJOR}::PrintSupport)
    if(MINGW)
        # The bundled QCustomPlot translation unit also needs this in the app.
        target_compile_options(ChronoPulseTraceNavigationTests PRIVATE -Wa,-mbig-obj)
    endif()
    add_test(NAME TraceNavigationTests COMMAND ChronoPulseTraceNavigationTests)
    set_tests_properties(TraceNavigationTests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # New Power Reserve state, asynchronous history, migration and real-widget tests.
    add_executable(ChronoPulsePowerReserveTests
        Tests/PowerReserveTests.cpp
        PowerReserve/PowerReserveModel.cpp
        PowerReserve/PowerReserveController.cpp
        PowerReserve/PowerReserveController.h
        PowerReserve/PowerReserveIo.cpp
        PowerReserve/PowerReserveWidget.cpp
        PowerReserve/PowerReserveWidget.h
        WatchAnalysis/TraceNavigationWidget.cpp
        WatchAnalysis/TracePyramid.h
        WatchAnalysis/TraceNavigationWidget.h
        WatchAnalysis/TraceViewport.h
        WatchAnalysis/TraceWindowCache.h
        WatchAnalysis/WatchAnalysisCommon.cpp
        WatchRecords/WatchTraceData.cpp
        WatchRecords/WatchDatabase.cpp
        PowerReserve/PowerReserveStorage.cpp
        WatchRecords/WatchToleranceProfile.cpp
        Isochronism/IsochronismModel.cpp
        Isochronism/IsochronismCurveAggregator.cpp
        Theme/ChronoPulseTheme.cpp
        Theme/ChronoPulsePlotStyle.cpp
        Theme/ChronoPulseThemeResources.qrc
        QCustomPlot/qcustomplot.cpp
        QCustomPlot/qcustomplot.h)
    target_include_directories(ChronoPulsePowerReserveTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/WatchRecords"
        "${CMAKE_CURRENT_SOURCE_DIR}/WatchAnalysis"
        "${CMAKE_CURRENT_SOURCE_DIR}/Theme"
        "${CMAKE_CURRENT_SOURCE_DIR}/QCustomPlot")
    target_compile_features(ChronoPulsePowerReserveTests PRIVATE cxx_std_17)
    target_link_libraries(ChronoPulsePowerReserveTests PRIVATE
        Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets
        Qt${QT_VERSION_MAJOR}::Sql Qt${QT_VERSION_MAJOR}::PrintSupport)
    if(MINGW)
        # The bundled QCustomPlot translation unit also needs this in the app.
        target_compile_options(ChronoPulsePowerReserveTests PRIVATE -Wa,-mbig-obj)
    endif()
    if(NOT MSVC)
        target_compile_options(ChronoPulsePowerReserveTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME PowerReserveTests COMMAND ChronoPulsePowerReserveTests)
    set_tests_properties(PowerReserveTests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # SQLite coverage verifies continuous 0h-to-Nh endpoint extraction,
    # persisted timing/continuity validation, atomic promotion, robust curve
    # aggregation, preservation of prior ISO results, and cascades.
    add_executable(ChronoPulseIsochronismPersistenceTests
        Tests/IsochronismPersistenceTests.cpp
        MovementType.h
        TourbillonPolar/TourbillonPolarConfigPolicy.h
        TourbillonPolar/TourbillonPolarPositions.h
        WatchRecords/WatchDatabase.h
        WatchRecords/WatchDatabase.cpp
        PowerReserve/PowerReserveStorage.cpp
        WatchRecords/WatchToleranceProfile.h
        WatchRecords/WatchToleranceProfile.cpp
        Isochronism/IsochronismModel.h
        Isochronism/IsochronismModel.cpp
        Isochronism/IsochronismCurveAggregator.h
        Isochronism/IsochronismCurveAggregator.cpp
    )
    target_include_directories(ChronoPulseIsochronismPersistenceTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/WatchRecords")
    target_link_libraries(ChronoPulseIsochronismPersistenceTests PRIVATE
        Qt${QT_VERSION_MAJOR}::Core
        Qt${QT_VERSION_MAJOR}::Sql)
    target_compile_features(ChronoPulseIsochronismPersistenceTests PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulseIsochronismPersistenceTests PRIVATE /W4)
    else()
        target_compile_options(ChronoPulseIsochronismPersistenceTests PRIVATE
            -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME IsochronismPersistenceTests
             COMMAND ChronoPulseIsochronismPersistenceTests)

    # The Visible Tabs page is presentation-only. Exercise ordered option
    # construction, signal blocking during restore, stable object names, and
    # measurement-run editing locks without constructing MainWindow.
    add_executable(ChronoPulseVisibleTabsSettingsTests
        Tests/VisibleTabsSettingsTests.cpp
        VisibleTabsSettingsWidget.h
        VisibleTabsSettingsWidget.cpp
    )
    target_include_directories(ChronoPulseVisibleTabsSettingsTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(ChronoPulseVisibleTabsSettingsTests PRIVATE
        Qt${QT_VERSION_MAJOR}::Core
        Qt${QT_VERSION_MAJOR}::Widgets)
    target_compile_features(ChronoPulseVisibleTabsSettingsTests PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(ChronoPulseVisibleTabsSettingsTests PRIVATE /W4)
    else()
        target_compile_options(ChronoPulseVisibleTabsSettingsTests PRIVATE
            -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME VisibleTabsSettingsTests
             COMMAND ChronoPulseVisibleTabsSettingsTests)
    set_tests_properties(VisibleTabsSettingsTests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# ---------------------------------------------------------------------------
# Self-contained Linux Debian package
# ---------------------------------------------------------------------------
#
# ChronoPulse is built on the target Linux architecture with Qt from the Qt
# Online Installer (for example, ~/Qt/6.11.1/gcc_arm64 or gcc_64). Those Qt
# libraries are not managed by apt on another machine, so the package deploys
# the required Qt libraries and plugins beside the application under /opt/chronopulse.
# System libraries remain normal Debian dependencies and are discovered by
# dpkg-shlibdeps when CPack creates the package.
if(CHRONOPULSE_SELF_CONTAINED_LINUX_DEB)
    message(STATUS
        "ChronoPulse Linux package flavor: ${CHRONOPULSE_LINUX_PACKAGE_FLAVOR}; "
        "Debian release: ${CHRONOPULSE_DEB_RELEASE}")

    if(NOT QT_VERSION_MAJOR EQUAL 6 OR QT_VERSION VERSION_LESS 6.11)
        message(FATAL_ERROR
            "The Linux package requires Qt 6.11 or newer. "
            "The current Qt version is ${QT_VERSION}.")
    endif()

    set(CHRONOPULSE_DEPLOY_PLUGINS_DIR "opt/chronopulse/plugins")

    # Install a deterministic qt.conf beside the packaged executable.  Using a
    # static file avoids Qt's GENERATE_QT_CONF path calculation, which can see
    # GNUInstallDirs' root-prefix compatibility path (usr/opt/...) instead of
    # the actual package path (/opt/...).
    install(
        FILES "${CMAKE_CURRENT_SOURCE_DIR}/Packaging/Linux/qt.conf"
        DESTINATION "${CMAKE_INSTALL_BINDIR}"
    )

    # Analyze the build-tree executable. Its build RPATH still points to the
    # selected Qt kit, which lets CMake resolve the private Qt runtime before
    # the executable is copied into CPack's temporary staging directory.
    set(CHRONOPULSE_DEPLOY_EXECUTABLE
        "${CMAKE_CURRENT_BINARY_DIR}/ChronoPulse")

    find_program(CHRONOPULSE_OBJDUMP_EXECUTABLE NAMES objdump REQUIRED)

    # Do not pass the executable path through qt_generate_deploy_script().
    # Qt's versionless macro forwards CONTENT through an extra argument-parsing
    # layer, and on the affected Qt 6.11/CMake 3.31 Raspberry Pi setup the
    # embedded path was generated as an empty string. Configure this install-
    # time script directly so both absolute tool paths are written literally.
    set(CHRONOPULSE_QT_DEPLOY_SCRIPT
        "${CMAKE_CURRENT_BINARY_DIR}/.qt/deploy_ChronoPulse_direct.cmake")
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/.qt")
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/Packaging/Linux/deploy_qt_runtime.cmake.in"
        "${CHRONOPULSE_QT_DEPLOY_SCRIPT}"
        @ONLY
    )
    install(SCRIPT "${CHRONOPULSE_QT_DEPLOY_SCRIPT}")

    set(CPACK_GENERATOR "DEB")
    set(CPACK_PACKAGE_NAME "chronopulse")
    set(CPACK_PACKAGE_VENDOR "ChronoPulse")
    set(CPACK_PACKAGE_CONTACT "Daniel Plakosh")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY
        "Mechanical watch timing and analysis application")
    set(CPACK_PACKAGE_VERSION "${CHRONOPULSE_VERSION}")
    set(CPACK_PACKAGE_FILE_NAME
        "chronopulse-${CHRONOPULSE_VERSION}-${CMAKE_SYSTEM_PROCESSOR}")
    set(CPACK_PACKAGING_INSTALL_PREFIX "/")

    # Make the Debian staging mode explicit. The DEB generator normally uses
    # DESTDIR staging itself, and Qt exposes the resulting full staging path as
    # QT_DEPLOY_PREFIX to install-time deployment scripts.
    set(CPACK_SET_DESTDIR ON)

    set(CPACK_VERBATIM_VARIABLES ON)
    set(CPACK_STRIP_FILES ON)

    set(CPACK_DEBIAN_PACKAGE_NAME "chronopulse")
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Daniel Plakosh")
    set(CPACK_DEBIAN_PACKAGE_RELEASE "${CHRONOPULSE_DEB_RELEASE}")
    set(CPACK_DEBIAN_PACKAGE_SECTION "science")
    set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
    set(CPACK_DEBIAN_FILE_NAME "DEB-DEFAULT")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)

    # Refresh desktop and icon caches when the corresponding optional desktop
    # utilities are present.  The scripts intentionally succeed when those
    # utilities are absent (for example, on a minimal/headless Pi image).
    set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
        "${CMAKE_CURRENT_SOURCE_DIR}/Packaging/Linux/postinst"
        "${CMAKE_CURRENT_SOURCE_DIR}/Packaging/Linux/postrm"
    )

    include(CPack)
endif()
