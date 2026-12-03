#include <QtGlobal>
#if defined(Q_OS_LINUX)
#include "LinuxAudio.h"
#include "MainWindow.h"

#include <alsa/asoundlib.h>

#include <QAudioDevice>
#include <QDebug>
#include <QMediaDevices>
#include <QObject>
#include <QRegularExpression>
#include <QSocketNotifier>

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <vector>



// Needs libasound2-dev - sudo apt-get install libasound2-dev

/*

    Set microphone gain and disable AGC using exact ALSA names.

    Arguments:

        argv[1] = exact ALSA card name
        argv[2] = exact mic volume element/control name
        argv[3] = volume percent, 0..100
        argv[4] = exact AGC element/control name

    Example:

        ./alsa_set_mic "USB Audio Device" "Mic" 75 "Auto Gain Control"

    Notes:

        This program supports both ALSA simple mixer names and raw ALSA
        control names.

        Simple mixer examples:

            "Mic"
            "Capture"
            "Internal Mic"

        Raw control examples:

            "Mic Capture Volume"
            "Capture Volume"
            "Auto Gain Control"
            "Mic Auto Gain Control"

        The card name must exactly match one of ALSA's reported card names,
        long names, IDs, mixer names, or driver names.
*/

static const char *elem_type_to_string(snd_ctl_elem_type_t type);
static void print_element_info(snd_ctl_t *ctl, snd_ctl_elem_id_t *id);
static void list_card_elements(int card_number);
static long percent_to_raw(long minv, long maxv, int percent);
static int open_simple_mixer(int card, snd_mixer_t **mixer_out);
static snd_mixer_elem_t *find_simple_element_exact(snd_mixer_t *mixer,const char *element_name);
static int set_mic_gain_simple(int card,const char *mic_element_name,int percent);
static int set_mic_gain_raw_control(int card,const char *control_name,int percent);
static int get_mic_gain_simple(int card,const char *mic_element_name,float *percent_out);
static int get_mic_gain_raw_control(int card,const char *control_name,float *percent_out);
static int get_boolean_simple(int card,const char *boolean_element_name,bool *enabled_out);
static int get_boolean_raw_control(int card,const char *control_name,bool *enabled_out);
static int set_boolean_simple(int card,const char *element_name,bool enabled);
static int set_boolean_raw_control(int card,const char *control_name,bool enabled);
static float raw_to_percent(long minv,long maxv,long raw);

static int find_card_for_qmedia_description(const QString& description);
static std::string find_gain_control_name(int card);
static std::string find_agc_control_name(int card);
static std::string find_enhancements_control_name(int card);

namespace
{

/*
 * Selects the Qt 6 QSocketNotifier::activated overload that carries both the
 * socket descriptor and notifier type.
 *
 * Some Qt 6 releases expose the signal's private QPrivateSignal parameter in
 * the C++ member-function type even though the documented signal has two
 * public arguments.  Deducing that trailing type keeps this connection
 * compatible across those Qt 6 header variants without naming a private Qt
 * implementation type or using the deprecated int-descriptor overload.
 */
constexpr auto socket_notifier_activated_signal(
    void (QSocketNotifier::*signal)(QSocketDescriptor,
                                    QSocketNotifier::Type)) noexcept
{
    return signal;
}

template <typename PrivateSignal>
constexpr auto socket_notifier_activated_signal(
    void (QSocketNotifier::*signal)(QSocketDescriptor,
                                    QSocketNotifier::Type,
                                    PrivateSignal)) noexcept
{
    return signal;
}

/*
 * Bridges ALSA control events into Qt's event loop.  QSocketNotifier avoids a
 * polling timer and avoids a second thread: ALSA wakes the application only
 * when the card reports a control change.
 *
 * ALSA simple-mixer elements may be composed from differently named raw
 * controls.  For that reason an event is treated only as a wake-up signal;
 * the two configured values are re-read through the same simple/raw fallback
 * paths used elsewhere, then compared with cached values.  This produces one
 * callback only when the effective microphone gain or AGC state changed.
 */
class LinuxAudioMonitor final : public QObject
{
    enum class ControlAccess
    {
        Unresolved,
        SimpleMixer,
        RawControl
    };

public:
    explicit LinuxAudioMonitor(QObject *parent = nullptr)
        : QObject(parent)
    {
    }

    ~LinuxAudioMonitor() override
    {
        stop();
    }

    bool start(MainWindow *window,
               int card,
               const char *gain_name,
               const char *agc_name,
               const char *enhancements_name = nullptr)
    {
        stop();

        if (!window || card < 0)
            return false;

        char hw_name[32];
        snprintf(hw_name, sizeof(hw_name), "hw:%d", card);

        int err = snd_ctl_open(&mControl, hw_name, SND_CTL_NONBLOCK);
        if (err < 0) {
            qWarning() << "Could not open ALSA control device"
                       << hw_name << ':' << snd_strerror(err);
            mControl = nullptr;
            return false;
        }

        err = snd_ctl_subscribe_events(mControl, 1);
        if (err < 0) {
            qWarning() << "Could not subscribe to ALSA control events for"
                       << hw_name << ':' << snd_strerror(err);
            stop();
            return false;
        }

        const int descriptor_count = snd_ctl_poll_descriptors_count(mControl);
        if (descriptor_count <= 0) {
            qWarning() << "ALSA returned no poll descriptors for" << hw_name;
            stop();
            return false;
        }

        std::vector<pollfd> descriptors(
            static_cast<std::size_t>(descriptor_count));
        err = snd_ctl_poll_descriptors(
            mControl, descriptors.data(), descriptor_count);
        if (err < 0) {
            qWarning() << "Could not obtain ALSA poll descriptors for"
                       << hw_name << ':' << snd_strerror(err);
            stop();
            return false;
        }

        mWindow = window;
        mCard = card;
        mGainName = gain_name ? gain_name : "";
        mAgcName = agc_name ? agc_name : "";
        mEnhancementsName = enhancements_name ? enhancements_name : "";

        for (const pollfd &descriptor : descriptors) {
            if (descriptor.fd < 0 || !(descriptor.events & POLLIN))
                continue;

            auto notifier = std::make_unique<QSocketNotifier>(
                descriptor.fd, QSocketNotifier::Read);
            notifier->setEnabled(false);

            QObject::connect(
                notifier.get(),
                socket_notifier_activated_signal(
                    &QSocketNotifier::activated),
                this,
                &LinuxAudioMonitor::handleActivated);

            mNotifiers.push_back(std::move(notifier));
        }

        if (mNotifiers.empty()) {
            qWarning() << "ALSA returned no readable poll descriptors for"
                       << hw_name;
            stop();
            return false;
        }

        // Establish the comparison baseline without generating startup events.
        refreshValues(false);
        mActive = true;
        for (const auto &notifier : mNotifiers)
            notifier->setEnabled(true);
        return true;
    }

    void stop()
    {
        mActive = false;

        for (const auto &notifier : mNotifiers)
            notifier->setEnabled(false);
        mNotifiers.clear();

        if (mControl) {
            snd_ctl_subscribe_events(mControl, 0);
            snd_ctl_close(mControl);
            mControl = nullptr;
        }

        mWindow = nullptr;
        mCard = -1;
        mGainName.clear();
        mAgcName.clear();
        mEnhancementsName.clear();
        mHaveGain = false;
        mHaveAgc = false;
        mHaveEnhancements = false;
        mGainAccess = ControlAccess::Unresolved;
        mAgcAccess = ControlAccess::Unresolved;
        mEnhancementsAccess = ControlAccess::Unresolved;
    }

    void refreshNow(bool notifyChanges = true)
    {
        refreshValues(notifyChanges);
    }

    void setWindow(MainWindow *window)
    {
        mWindow = window;
    }

private:
    int readGainPercent(float *gain_percent)
    {
        if (mGainName.empty())
            return -ENOENT;

        if (mGainAccess == ControlAccess::SimpleMixer)
            return get_mic_gain_simple(
                mCard, mGainName.c_str(), gain_percent);

        if (mGainAccess == ControlAccess::RawControl)
            return get_mic_gain_raw_control(
                mCard, mGainName.c_str(), gain_percent);

        int err = get_mic_gain_simple(
            mCard, mGainName.c_str(), gain_percent);
        if (err == 0) {
            mGainAccess = ControlAccess::SimpleMixer;
            return 0;
        }

        err = get_mic_gain_raw_control(
            mCard, mGainName.c_str(), gain_percent);
        if (err == 0)
            mGainAccess = ControlAccess::RawControl;
        return err;
    }

    int readBooleanControl(const std::string& name,
                           ControlAccess& access,
                           bool *enabled)
    {
        if (name.empty())
            return -ENOENT;

        if (access == ControlAccess::SimpleMixer)
            return get_boolean_simple(mCard, name.c_str(), enabled);

        if (access == ControlAccess::RawControl)
            return get_boolean_raw_control(mCard, name.c_str(), enabled);

        int err = get_boolean_simple(mCard, name.c_str(), enabled);
        if (err == 0) {
            access = ControlAccess::SimpleMixer;
            return 0;
        }

        err = get_boolean_raw_control(mCard, name.c_str(), enabled);
        if (err == 0)
            access = ControlAccess::RawControl;
        return err;
    }

    void handleActivated(QSocketDescriptor, QSocketNotifier::Type)
    {
        if (!mActive || !mControl)
            return;

        // All descriptors share one ALSA event queue. Disable every notifier
        // while the queue is drained so one event cannot be processed twice.
        for (const auto &notifier : mNotifiers)
            notifier->setEnabled(false);

        bool control_event_received = false;
        bool fatal_read_error = false;
        snd_ctl_event_t *event;
        snd_ctl_event_alloca(&event);

        for (;;) {
            const int err = snd_ctl_read(mControl, event);
            if (err == -EINTR)
                continue;
            if (err == -EAGAIN)
                break;
            if (err < 0) {
                qWarning() << "Could not read ALSA control event:"
                           << snd_strerror(err);
                fatal_read_error = true;
                break;
            }
            if (err == 0)
                break;
            if (snd_ctl_event_get_type(event) == SND_CTL_EVENT_ELEM)
                control_event_received = true;
        }

        if (fatal_read_error) {
            // Leave the notifiers disabled to avoid a hot error loop.
            mActive = false;
            snd_ctl_subscribe_events(mControl, 0);
            snd_ctl_close(mControl);
            mControl = nullptr;
            return;
        }

        if (control_event_received)
            refreshValues(true);

        if (mActive) {
            for (const auto &notifier : mNotifiers)
                notifier->setEnabled(true);
        }
    }

    void refreshValues(bool notify_changes)
    {
        float gain_percent = 0.0f;
        int err = readGainPercent(&gain_percent);
        if (err == 0) {
            const float normalized =
                std::clamp(gain_percent / 100.0f, 0.0f, 1.0f);
            if (mHaveGain && notify_changes && mWindow &&
                std::fabs(normalized - mLastGain) > 0.0005f) {
                emit mWindow->MicrophoneGainChanged(normalized);
            }

            mLastGain = normalized;
            mHaveGain = true;
        }

        bool agc_enabled = false;
        err = readBooleanControl(mAgcName, mAgcAccess, &agc_enabled);
        if (err == 0) {
            if (mHaveAgc && notify_changes && mWindow &&
                agc_enabled != mLastAgcEnabled) {
                emit mWindow->MicrophoneAgcStatusChanged(agc_enabled);
            }

            mLastAgcEnabled = agc_enabled;
            mHaveAgc = true;
        }

        bool enhancements_enabled = false;
        err = readBooleanControl(
            mEnhancementsName,
            mEnhancementsAccess,
            &enhancements_enabled);
        if (err == 0) {
            if (mHaveEnhancements && notify_changes && mWindow &&
                enhancements_enabled != mLastEnhancementsEnabled) {
                emit mWindow->MicrophoneEnhancementsStatusChanged(
                    enhancements_enabled);
            }

            mLastEnhancementsEnabled = enhancements_enabled;
            mHaveEnhancements = true;
        }
    }

    MainWindow *mWindow = nullptr;
    snd_ctl_t *mControl = nullptr;
    std::vector<std::unique_ptr<QSocketNotifier>> mNotifiers;
    std::string mGainName;
    std::string mAgcName;
    std::string mEnhancementsName;
    int mCard = -1;
    float mLastGain = 0.0f;
    bool mLastAgcEnabled = false;
    bool mLastEnhancementsEnabled = false;
    bool mHaveGain = false;
    bool mHaveAgc = false;
    bool mHaveEnhancements = false;
    bool mActive = false;
    ControlAccess mGainAccess = ControlAccess::Unresolved;
    ControlAccess mAgcAccess = ControlAccess::Unresolved;
    ControlAccess mEnhancementsAccess = ControlAccess::Unresolved;
};

MainWindow *gLinuxAudioWindow = nullptr;
std::unique_ptr<LinuxAudioMonitor> gLinuxAudioMonitor;
int gControlledCard = -1;
std::string gGainControlName;
std::string gAgcControlName;
std::string gEnhancementsControlName;

} // namespace

void SetMicrophoneCallbackContext(MainWindow *window)
{
    gLinuxAudioWindow = window;
    if (gLinuxAudioMonitor)
        gLinuxAudioMonitor->setWindow(window);
}

bool ControlMicrophone(QString Name, const QByteArray& DeviceId)
{
    Q_UNUSED(DeviceId);
    ReleaseMicrophone();

    if (Name.isEmpty())
        return false;

    const int card = find_card_for_qmedia_description(Name);
    if (card < 0) {
        qWarning() << "Could not map QMediaDevices input to an ALSA card:"
                   << Name;
        return false;
    }

    gControlledCard = card;
    gGainControlName = find_gain_control_name(card);
    gAgcControlName = find_agc_control_name(card);
    gEnhancementsControlName = find_enhancements_control_name(card);

    // Discovery is deliberately conservative, but validate every selected
    // binding through the same read path used by the public getters.  A name
    // alone is not enough to claim that a capability is available.
    if (!gGainControlName.empty()) {
        float percent = 0.0f;
        int err = get_mic_gain_simple(
            card, gGainControlName.c_str(), &percent);
        if (err < 0) {
            err = get_mic_gain_raw_control(
                card, gGainControlName.c_str(), &percent);
        }
        if (err < 0)
            gGainControlName.clear();
    }

    if (!gAgcControlName.empty()) {
        bool enabled = false;
        int err = get_boolean_simple(card, gAgcControlName.c_str(), &enabled);
        if (err < 0) {
            err = get_boolean_raw_control(
                card, gAgcControlName.c_str(), &enabled);
        }
        if (err == 0) {
            int writeErr = set_boolean_simple(
                card, gAgcControlName.c_str(), enabled);
            if (writeErr < 0) {
                writeErr = set_boolean_raw_control(
                    card, gAgcControlName.c_str(), enabled);
            }
            if (writeErr < 0)
                err = writeErr;
        }
        if (err < 0)
            gAgcControlName.clear();
    }

    if (!gEnhancementsControlName.empty()) {
        bool enabled = false;
        int err = get_boolean_simple(
            card, gEnhancementsControlName.c_str(), &enabled);
        if (err < 0) {
            err = get_boolean_raw_control(
                card, gEnhancementsControlName.c_str(), &enabled);
        }
        if (err == 0) {
            int writeErr = set_boolean_simple(
                card, gEnhancementsControlName.c_str(), enabled);
            if (writeErr < 0) {
                writeErr = set_boolean_raw_control(
                    card, gEnhancementsControlName.c_str(), enabled);
            }
            if (writeErr < 0)
                err = writeErr;
        }
        if (err < 0)
            gEnhancementsControlName.clear();
    }

    qInfo() << "Controlling ALSA microphone" << Name
            << "on card" << card
            << "gain control"
            << QString::fromStdString(gGainControlName)
            << "AGC control"
            << QString::fromStdString(gAgcControlName)
            << "enhancements control"
            << QString::fromStdString(gEnhancementsControlName);

    if (gLinuxAudioWindow &&
        (!gGainControlName.empty() ||
         !gAgcControlName.empty() ||
         !gEnhancementsControlName.empty())) {
        if (!gLinuxAudioMonitor)
            gLinuxAudioMonitor = std::make_unique<LinuxAudioMonitor>();

        if (!gLinuxAudioMonitor->start(
                gLinuxAudioWindow,
                gControlledCard,
                gGainControlName.empty()
                    ? nullptr : gGainControlName.c_str(),
                gAgcControlName.empty()
                    ? nullptr : gAgcControlName.c_str(),
                gEnhancementsControlName.empty()
                    ? nullptr : gEnhancementsControlName.c_str())) {
            qWarning() << "The ALSA controls were selected, but event monitoring"
                          " could not be started.";
        }
    }

    return true;
}

bool MicrophoneHasGain()
{
    return gControlledCard >= 0 && !gGainControlName.empty();
}

bool MicrophoneHasAGC()
{
    return gControlledCard >= 0 && !gAgcControlName.empty();
}

bool MicrophoneHasEnhancements()
{
    return gControlledCard >= 0 && !gEnhancementsControlName.empty();
}

bool SetGain(float gain)
{
    if (!MicrophoneHasGain())
        return false;

    const int percent = static_cast<int>(std::lround(
        std::clamp(gain, 0.0f, 1.0f) * 100.0f));

    int err = set_mic_gain_simple(
        gControlledCard, gGainControlName.c_str(), percent);
    if (err < 0) {
        err = set_mic_gain_raw_control(
            gControlledCard, gGainControlName.c_str(), percent);
    }

    if (err < 0) {
        qWarning() << "Could not set ALSA microphone gain:"
                   << snd_strerror(err);
        return false;
    }

    if (gLinuxAudioMonitor)
        gLinuxAudioMonitor->refreshNow(true);
    return true;
}

bool SetMicrophoneAGC(bool enabled)
{
    if (!MicrophoneHasAGC())
        return false;

    int err = set_boolean_simple(
        gControlledCard, gAgcControlName.c_str(), enabled);
    if (err < 0) {
        err = set_boolean_raw_control(
            gControlledCard, gAgcControlName.c_str(), enabled);
    }

    if (err < 0) {
        qWarning() << "Could not set ALSA AGC state:"
                   << snd_strerror(err);
        return false;
    }

    if (gLinuxAudioMonitor)
        gLinuxAudioMonitor->refreshNow(true);
    return true;
}

bool SetMicrophoneEnhancements(bool enabled)
{
    if (!MicrophoneHasEnhancements())
        return false;

    int err = set_boolean_simple(
        gControlledCard, gEnhancementsControlName.c_str(), enabled);
    if (err < 0) {
        err = set_boolean_raw_control(
            gControlledCard,
            gEnhancementsControlName.c_str(),
            enabled);
    }

    if (err < 0) {
        qWarning() << "Could not set ALSA enhancements state:"
                   << snd_strerror(err);
        return false;
    }

    if (gLinuxAudioMonitor)
        gLinuxAudioMonitor->refreshNow(true);
    return true;
}

float GetGain()
{
    if (!MicrophoneHasGain())
        return -1.0f;

    float percent = 0.0f;
    int err = get_mic_gain_simple(
        gControlledCard, gGainControlName.c_str(), &percent);
    if (err < 0) {
        err = get_mic_gain_raw_control(
            gControlledCard, gGainControlName.c_str(), &percent);
    }

    if (err < 0)
        return -1.0f;

    return std::clamp(percent / 100.0f, 0.0f, 1.0f);
}

bool GetMicrophoneAGC()
{
    if (!MicrophoneHasAGC())
        return false;

    bool enabled = false;
    int err = get_boolean_simple(
        gControlledCard, gAgcControlName.c_str(), &enabled);
    if (err < 0) {
        err = get_boolean_raw_control(
            gControlledCard, gAgcControlName.c_str(), &enabled);
    }

    return err == 0 && enabled;
}

bool GetMicrophoneEnhancements()
{
    if (!MicrophoneHasEnhancements())
        return false;

    bool enabled = false;
    int err = get_boolean_simple(
        gControlledCard,
        gEnhancementsControlName.c_str(),
        &enabled);
    if (err < 0) {
        err = get_boolean_raw_control(
            gControlledCard,
            gEnhancementsControlName.c_str(),
            &enabled);
    }

    return err == 0 && enabled;
}

MicrophoneProcessingWrite ForceMicrophoneEnhancementsOff()
{
    // ALSA differs from Windows here: an enhancements mixer control either
    // exists on the card or it does not, and a control that does not exist
    // cannot be created by writing to it. The capability test is therefore
    // meaningful on this platform and is retained.
    if (!MicrophoneHasEnhancements())
        return MicrophoneProcessingWrite::NotApplicable;

    return SetMicrophoneEnhancements(false)
        ? MicrophoneProcessingWrite::Applied
        : MicrophoneProcessingWrite::Failed;
}

QString MicrophoneEnhancementsDiagnostics()
{
    if (gControlledCard < 0)
        return QStringLiteral("No ALSA card is under control.");

    if (gEnhancementsControlName.empty()) {
        return QStringLiteral(
            "ALSA card %1 exposes no enhancements mixer control.")
            .arg(gControlledCard);
    }

    return QStringLiteral("ALSA card %1 enhancements control '%2' is %3.")
        .arg(gControlledCard)
        .arg(QString::fromStdString(gEnhancementsControlName))
        .arg(GetMicrophoneEnhancements() ? QStringLiteral("enabled")
                                         : QStringLiteral("disabled"));
}

void ReleaseMicrophone()
{
    if (gLinuxAudioMonitor) {
        gLinuxAudioMonitor->stop();
        gLinuxAudioMonitor.reset();
    }

    gControlledCard = -1;
    gGainControlName.clear();
    gAgcControlName.clear();
    gEnhancementsControlName.clear();
}




static long percent_to_raw(long minv, long maxv, int percent)
{
    if (percent < 0)
        percent = 0;

    if (percent > 100)
        percent = 100;

    return minv + ((maxv - minv) * percent) / 100;
}

namespace
{

QString normalizedAudioName(QString value)
{
    value = value.toCaseFolded();
    value.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")),
                  QStringLiteral(" "));
    return value.simplified();
}

int nameMatchScore(const QString& description, const QString& candidate)
{
    if (candidate.isEmpty())
        return -1;

    if (description.compare(candidate, Qt::CaseInsensitive) == 0)
        return 10000;

    const QString normalizedDescription = normalizedAudioName(description);
    const QString normalizedCandidate = normalizedAudioName(candidate);
    if (normalizedDescription == normalizedCandidate)
        return 9000;

    if (normalizedCandidate.size() >= 4 &&
        normalizedDescription.contains(normalizedCandidate)) {
        return 5000 + normalizedCandidate.size();
    }

    if (normalizedDescription.size() >= 4 &&
        normalizedCandidate.contains(normalizedDescription)) {
        return 4000 + normalizedDescription.size();
    }

    return -1;
}

int gainControlScore(const QString& name)
{
    const QString n = normalizedAudioName(name);
    if (n.contains(QStringLiteral("boost")) ||
        n.contains(QStringLiteral("playback")) ||
        n.contains(QStringLiteral("auto gain")) ||
        n == QStringLiteral("agc")) {
        return -1;
    }

    if (n == QStringLiteral("mic"))
        return 1000;
    if (n == QStringLiteral("internal mic"))
        return 990;
    if (n == QStringLiteral("microphone"))
        return 980;
    if (n == QStringLiteral("capture"))
        return 900;
    if (n.contains(QStringLiteral("mic")) &&
        n.contains(QStringLiteral("capture")) &&
        n.contains(QStringLiteral("volume"))) {
        return 880;
    }
    if (n.contains(QStringLiteral("microphone")) &&
        n.contains(QStringLiteral("volume"))) {
        return 860;
    }
    if (n.contains(QStringLiteral("mic")) &&
        n.contains(QStringLiteral("volume"))) {
        return 840;
    }
    if (n.contains(QStringLiteral("capture")) &&
        n.contains(QStringLiteral("volume"))) {
        return 800;
    }
    if (n.contains(QStringLiteral("mic")))
        return 700;
    if (n.contains(QStringLiteral("capture")))
        return 650;
    return -1;
}

int agcControlScore(const QString& name)
{
    const QString n = normalizedAudioName(name);
    if (n == QStringLiteral("auto gain control"))
        return 1000;
    if (n.contains(QStringLiteral("automatic gain control")))
        return 980;
    if (n.contains(QStringLiteral("auto gain control")))
        return 960;
    if (n == QStringLiteral("agc"))
        return 940;
    if (n.split(QLatin1Char(' ')).contains(QStringLiteral("agc")))
        return 900;
    return -1;
}

int enhancementsControlScore(const QString& name)
{
    const QString n = normalizedAudioName(name);
    if (n == QStringLiteral("audio enhancements"))
        return 1000;
    if (n == QStringLiteral("enhancements"))
        return 980;
    if (n.contains(QStringLiteral("audio enhancement")))
        return 950;
    if (n.contains(QStringLiteral("enhancement")))
        return 900;
    return -1;
}

template <typename ScoreFunction, typename AcceptFunction>
std::string findBestSimpleControl(int card,
                                  ScoreFunction scoreFunction,
                                  AcceptFunction acceptFunction)
{
    snd_mixer_t *mixer = nullptr;
    if (open_simple_mixer(card, &mixer) < 0)
        return {};

    int bestScore = -1;
    std::string bestName;
    bool ambiguous = false;

    for (snd_mixer_elem_t *element = snd_mixer_first_elem(mixer);
         element;
         element = snd_mixer_elem_next(element)) {
        if (!snd_mixer_selem_is_active(element) || !acceptFunction(element))
            continue;

        const char *rawName = snd_mixer_selem_get_name(element);
        if (!rawName)
            continue;

        const int score = scoreFunction(QString::fromUtf8(rawName));
        if (score < 0)
            continue;

        if (score > bestScore) {
            bestScore = score;
            bestName = rawName;
            ambiguous = false;
        }
        else if (score == bestScore && bestName != rawName) {
            ambiguous = true;
        }
    }

    snd_mixer_close(mixer);
    return ambiguous ? std::string() : bestName;
}

template <typename ScoreFunction, typename AcceptFunction>
std::string findBestRawControl(int card,
                               ScoreFunction scoreFunction,
                               AcceptFunction acceptFunction)
{
    char hwName[32];
    snprintf(hwName, sizeof(hwName), "hw:%d", card);

    snd_ctl_t *control = nullptr;
    snd_ctl_elem_list_t *list = nullptr;
    if (snd_ctl_open(&control, hwName, 0) < 0)
        return {};

    int err = snd_ctl_elem_list_malloc(&list);
    if (err < 0) {
        snd_ctl_close(control);
        return {};
    }

    err = snd_ctl_elem_list(control, list);
    if (err < 0)
        goto done;

    {
        const int count = snd_ctl_elem_list_get_count(list);
        err = snd_ctl_elem_list_alloc_space(list, count);
        if (err < 0)
            goto done;
        err = snd_ctl_elem_list(control, list);
        if (err < 0)
            goto done;

        int bestScore = -1;
        std::string bestName;
        bool ambiguous = false;

        for (int i = 0; i < count; ++i) {
            snd_ctl_elem_id_t *id;
            snd_ctl_elem_info_t *info;
            snd_ctl_elem_id_alloca(&id);
            snd_ctl_elem_info_alloca(&info);
            snd_ctl_elem_list_get_id(list, i, id);
            snd_ctl_elem_info_set_id(info, id);
            if (snd_ctl_elem_info(control, info) < 0 ||
                !snd_ctl_elem_info_is_readable(info) ||
                !snd_ctl_elem_info_is_writable(info) ||
                !acceptFunction(info)) {
                continue;
            }

            const char *rawName = snd_ctl_elem_id_get_name(id);
            if (!rawName)
                continue;

            const int score = scoreFunction(QString::fromUtf8(rawName));
            if (score < 0)
                continue;

            if (score > bestScore) {
                bestScore = score;
                bestName = rawName;
                ambiguous = false;
            }
            else if (score == bestScore && bestName != rawName) {
                ambiguous = true;
            }
        }

        if (!ambiguous) {
            snd_ctl_elem_list_free_space(list);
            snd_ctl_elem_list_free(list);
            snd_ctl_close(control);
            return bestName;
        }
    }

done:
    if (list) {
        snd_ctl_elem_list_free_space(list);
        snd_ctl_elem_list_free(list);
    }
    snd_ctl_close(control);
    return {};
}

} // namespace

static int find_card_for_qmedia_description(const QString& description)
{
    QList<QAudioDevice> matches;
    for (const QAudioDevice& device : QMediaDevices::audioInputs()) {
        if (device.description() == description)
            matches.push_back(device);
    }

    if (matches.size() != 1) {
        qWarning() << "Expected one QMediaDevices input named" << description
                   << "but found" << matches.size();
        return -ENOENT;
    }

    const QString qtId = QString::fromUtf8(matches.constFirst().id());
    int card = -1;
    int bestCard = -1;
    int bestScore = -1;
    bool ambiguous = false;

    while (snd_card_next(&card) >= 0 && card >= 0) {
        char hwName[32];
        snprintf(hwName, sizeof(hwName), "hw:%d", card);

        snd_ctl_t *control = nullptr;
        snd_ctl_card_info_t *info;
        snd_ctl_card_info_alloca(&info);
        if (snd_ctl_open(&control, hwName, 0) < 0)
            continue;

        if (snd_ctl_card_info(control, info) < 0) {
            snd_ctl_close(control);
            continue;
        }

        const std::array<const char*, 5> names {{
            snd_ctl_card_info_get_id(info),
            snd_ctl_card_info_get_name(info),
            snd_ctl_card_info_get_longname(info),
            snd_ctl_card_info_get_mixername(info),
            snd_ctl_card_info_get_driver(info)
        }};

        int score = -1;
        for (const char *name : names) {
            if (!name)
                continue;
            score = std::max(
                score,
                nameMatchScore(description, QString::fromUtf8(name)));
        }

        const char *rawCardId = snd_ctl_card_info_get_id(info);
        const QString cardId = rawCardId
            ? QString::fromUtf8(rawCardId)
            : QString();
        const QString normalizedQtId = normalizedAudioName(qtId);
        const QString normalizedCardId = normalizedAudioName(cardId);
        if (normalizedCardId.size() >= 3 &&
            normalizedQtId.contains(normalizedCardId)) {
            score = std::max(
                score,
                20000 + static_cast<int>(normalizedCardId.size()));
        }

        snd_ctl_close(control);

        if (score > bestScore) {
            bestScore = score;
            bestCard = card;
            ambiguous = false;
        }
        else if (score >= 0 && score == bestScore) {
            ambiguous = true;
        }
    }

    if (bestScore < 0 || ambiguous)
        return ambiguous ? -EEXIST : -ENOENT;
    return bestCard;
}

static std::string find_gain_control_name(int card)
{
    std::string name = findBestSimpleControl(
        card,
        gainControlScore,
        [](snd_mixer_elem_t *element) {
            return snd_mixer_selem_has_capture_volume(element) != 0;
        });
    if (!name.empty())
        return name;

    return findBestRawControl(
        card,
        gainControlScore,
        [](snd_ctl_elem_info_t *info) {
            return snd_ctl_elem_info_get_type(info) ==
                SND_CTL_ELEM_TYPE_INTEGER;
        });
}

static std::string find_agc_control_name(int card)
{
    std::string name = findBestSimpleControl(
        card,
        agcControlScore,
        [](snd_mixer_elem_t *element) {
            return snd_mixer_selem_has_capture_switch(element) ||
                snd_mixer_selem_has_playback_switch(element);
        });
    if (!name.empty())
        return name;

    return findBestRawControl(
        card,
        agcControlScore,
        [](snd_ctl_elem_info_t *info) {
            const auto type = snd_ctl_elem_info_get_type(info);
            return type == SND_CTL_ELEM_TYPE_BOOLEAN ||
                (type == SND_CTL_ELEM_TYPE_INTEGER &&
                 snd_ctl_elem_info_get_min(info) == 0 &&
                 snd_ctl_elem_info_get_max(info) == 1);
        });
}

static std::string find_enhancements_control_name(int card)
{
    std::string name = findBestSimpleControl(
        card,
        enhancementsControlScore,
        [](snd_mixer_elem_t *element) {
            return snd_mixer_selem_has_capture_switch(element) ||
                snd_mixer_selem_has_playback_switch(element);
        });
    if (!name.empty())
        return name;

    return findBestRawControl(
        card,
        enhancementsControlScore,
        [](snd_ctl_elem_info_t *info) {
            const auto type = snd_ctl_elem_info_get_type(info);
            return type == SND_CTL_ELEM_TYPE_BOOLEAN ||
                (type == SND_CTL_ELEM_TYPE_INTEGER &&
                 snd_ctl_elem_info_get_min(info) == 0 &&
                 snd_ctl_elem_info_get_max(info) == 1);
        });
}

static int open_simple_mixer(int card, snd_mixer_t **mixer_out)
{
    char hw_name[32];
    int err;

    snprintf(hw_name, sizeof(hw_name), "hw:%d", card);

    err = snd_mixer_open(mixer_out, 0);
    if (err < 0)
        return err;

    err = snd_mixer_attach(*mixer_out, hw_name);
    if (err < 0)
        goto fail;

    err = snd_mixer_selem_register(*mixer_out, NULL, NULL);
    if (err < 0)
        goto fail;

    err = snd_mixer_load(*mixer_out);
    if (err < 0)
        goto fail;

    return 0;

fail:
    snd_mixer_close(*mixer_out);
    *mixer_out = NULL;
    return err;
}

/*
    Exact simple mixer element lookup.

    Example simple mixer names:

        "Mic"
        "Capture"
        "Internal Mic"
*/
static snd_mixer_elem_t *find_simple_element_exact(
    snd_mixer_t *mixer,
    const char *element_name
    )
{
    snd_mixer_elem_t *elem;

    for (elem = snd_mixer_first_elem(mixer);
         elem;
         elem = snd_mixer_elem_next(elem)) {

        const char *name;

        if (!snd_mixer_selem_is_active(elem))
            continue;

        name = snd_mixer_selem_get_name(elem);

        if (name && strcmp(name, element_name) == 0)
            return elem;
    }

    return NULL;
}

static float raw_to_percent(long minv, long maxv, long raw)
{
    if (maxv <= minv)
        return 0.0f;

    if (raw < minv)
        raw = minv;
    else if (raw > maxv)
        raw = maxv;

    const long double numerator =
        static_cast<long double>(raw) - static_cast<long double>(minv);
    const long double denominator =
        static_cast<long double>(maxv) - static_cast<long double>(minv);

    return static_cast<float>(numerator * 100.0L / denominator);
}

namespace
{

struct RawControlSnapshot
{
    snd_ctl_elem_type_t type = SND_CTL_ELEM_TYPE_NONE;
    long long minimum = 0;
    long long maximum = 0;
    std::vector<long long> values;
};

/* Reads one raw ALSA control by exact name and closes all temporary handles. */
int readRawControlExact(int card,
                        const char *control_name,
                        RawControlSnapshot *snapshot)
{
    if (!control_name || !snapshot)
        return -EINVAL;

    char hw_name[32];
    snprintf(hw_name, sizeof(hw_name), "hw:%d", card);

    snd_ctl_t *control = nullptr;
    snd_ctl_elem_list_t *list = nullptr;
    int err = snd_ctl_open(&control, hw_name, 0);
    if (err < 0)
        return err;

    err = snd_ctl_elem_list_malloc(&list);
    if (err < 0)
        goto done;

    err = snd_ctl_elem_list(control, list);
    if (err < 0)
        goto done;

    {
        const int count = snd_ctl_elem_list_get_count(list);
        err = snd_ctl_elem_list_alloc_space(list, count);
        if (err < 0)
            goto done;

        err = snd_ctl_elem_list(control, list);
        if (err < 0)
            goto done;

        for (int i = 0; i < count; ++i) {
            snd_ctl_elem_id_t *id;
            snd_ctl_elem_info_t *info;
            snd_ctl_elem_value_t *value;
            snd_ctl_elem_id_alloca(&id);
            snd_ctl_elem_info_alloca(&info);
            snd_ctl_elem_value_alloca(&value);

            snd_ctl_elem_list_get_id(list, i, id);
            const char *name = snd_ctl_elem_id_get_name(id);
            if (!name || strcmp(name, control_name) != 0)
                continue;

            snd_ctl_elem_info_set_id(info, id);
            err = snd_ctl_elem_info(control, info);
            if (err < 0)
                goto done;

            if (!snd_ctl_elem_info_is_readable(info)) {
                err = -EACCES;
                goto done;
            }

            snapshot->type = snd_ctl_elem_info_get_type(info);
            if (snapshot->type == SND_CTL_ELEM_TYPE_INTEGER) {
                snapshot->minimum = snd_ctl_elem_info_get_min(info);
                snapshot->maximum = snd_ctl_elem_info_get_max(info);
            }
            else {
                snapshot->minimum = 0;
                snapshot->maximum = 0;
            }

            const unsigned int value_count =
                snd_ctl_elem_info_get_count(info);
            if (value_count == 0) {
                err = -EINVAL;
                goto done;
            }

            snd_ctl_elem_value_set_id(value, id);
            err = snd_ctl_elem_read(control, value);
            if (err < 0)
                goto done;

            snapshot->values.clear();
            snapshot->values.reserve(value_count);

            for (unsigned int channel = 0;
                 channel < value_count;
                 ++channel) {
                switch (snapshot->type) {
                case SND_CTL_ELEM_TYPE_BOOLEAN:
                    snapshot->values.push_back(
                        snd_ctl_elem_value_get_boolean(value, channel));
                    break;

                case SND_CTL_ELEM_TYPE_INTEGER:
                    snapshot->values.push_back(
                        snd_ctl_elem_value_get_integer(value, channel));
                    break;

                case SND_CTL_ELEM_TYPE_ENUMERATED:
                    snapshot->values.push_back(
                        snd_ctl_elem_value_get_enumerated(value, channel));
                    break;

                default:
                    err = -EINVAL;
                    goto done;
                }
            }

            err = 0;
            goto done;
        }
    }

    err = -ENOENT;

done:
    if (list) {
        snd_ctl_elem_list_free_space(list);
        snd_ctl_elem_list_free(list);
    }

    if (control)
        snd_ctl_close(control);

    return err;
}

} // namespace

static int get_mic_gain_simple(int card,
                                 const char *mic_element_name,
                                 float *percent_out)
{
    if (!mic_element_name || !percent_out)
        return -EINVAL;

    snd_mixer_t *mixer = nullptr;
    int err = open_simple_mixer(card, &mixer);
    if (err < 0)
        return err;

    snd_mixer_elem_t *element =
        find_simple_element_exact(mixer, mic_element_name);
    if (!element || !snd_mixer_selem_has_capture_volume(element)) {
        snd_mixer_close(mixer);
        return element ? -EINVAL : -ENOENT;
    }

    long minimum = 0;
    long maximum = 0;
    err = snd_mixer_selem_get_capture_volume_range(
        element, &minimum, &maximum);
    if (err < 0) {
        snd_mixer_close(mixer);
        return err;
    }

    long double sum = 0.0L;
    int channel_count = 0;
    for (int channel = 0; channel <= SND_MIXER_SCHN_LAST; ++channel) {
        const auto channel_id =
            static_cast<snd_mixer_selem_channel_id_t>(channel);
        if (!snd_mixer_selem_has_capture_channel(element, channel_id))
            continue;

        long value = 0;
        err = snd_mixer_selem_get_capture_volume(
            element, channel_id, &value);
        if (err < 0) {
            snd_mixer_close(mixer);
            return err;
        }

        sum += static_cast<long double>(value);
        ++channel_count;
    }

    snd_mixer_close(mixer);
    if (channel_count == 0)
        return -EINVAL;

    const long average = static_cast<long>(
        (sum / static_cast<long double>(channel_count)) + 0.5L);
    *percent_out = raw_to_percent(minimum, maximum, average);
    return 0;
}

static int get_mic_gain_raw_control(int card,
                                      const char *control_name,
                                      float *percent_out)
{
    if (!control_name || !percent_out)
        return -EINVAL;

    RawControlSnapshot snapshot;
    const int err = readRawControlExact(card, control_name, &snapshot);
    if (err < 0)
        return err;

    if (snapshot.type != SND_CTL_ELEM_TYPE_INTEGER ||
        snapshot.values.empty()) {
        return -EINVAL;
    }

    long double sum = 0.0L;
    for (const long long value : snapshot.values)
        sum += static_cast<long double>(value);

    const long average = static_cast<long>(
        (sum / static_cast<long double>(snapshot.values.size())) + 0.5L);

    *percent_out = raw_to_percent(
        static_cast<long>(snapshot.minimum),
        static_cast<long>(snapshot.maximum),
        average);
    return 0;
}

static int get_boolean_simple(int card,
                          const char *boolean_element_name,
                          bool *enabled_out)
{
    if (!boolean_element_name || !enabled_out)
        return -EINVAL;

    snd_mixer_t *mixer = nullptr;
    int err = open_simple_mixer(card, &mixer);
    if (err < 0)
        return err;

    snd_mixer_elem_t *element =
        find_simple_element_exact(mixer, boolean_element_name);
    if (!element) {
        snd_mixer_close(mixer);
        return -ENOENT;
    }

    bool found_switch = false;
    bool enabled = false;

    if (snd_mixer_selem_has_capture_switch(element)) {
        for (int channel = 0; channel <= SND_MIXER_SCHN_LAST; ++channel) {
            const auto channel_id =
                static_cast<snd_mixer_selem_channel_id_t>(channel);
            if (!snd_mixer_selem_has_capture_channel(element, channel_id))
                continue;

            int value = 0;
            err = snd_mixer_selem_get_capture_switch(
                element, channel_id, &value);
            if (err < 0) {
                snd_mixer_close(mixer);
                return err;
            }

            found_switch = true;
            enabled = enabled || (value != 0);
        }
    }

    if (snd_mixer_selem_has_playback_switch(element)) {
        for (int channel = 0; channel <= SND_MIXER_SCHN_LAST; ++channel) {
            const auto channel_id =
                static_cast<snd_mixer_selem_channel_id_t>(channel);
            if (!snd_mixer_selem_has_playback_channel(element, channel_id))
                continue;

            int value = 0;
            err = snd_mixer_selem_get_playback_switch(
                element, channel_id, &value);
            if (err < 0) {
                snd_mixer_close(mixer);
                return err;
            }

            found_switch = true;
            enabled = enabled || (value != 0);
        }
    }

    snd_mixer_close(mixer);
    if (!found_switch)
        return -EINVAL;

    *enabled_out = enabled;
    return 0;
}

static int get_boolean_raw_control(int card,
                               const char *control_name,
                               bool *enabled_out)
{
    if (!control_name || !enabled_out)
        return -EINVAL;

    RawControlSnapshot snapshot;
    const int err = readRawControlExact(card, control_name, &snapshot);
    if (err < 0)
        return err;

    if (snapshot.values.empty())
        return -EINVAL;

    bool enabled = false;
    for (const long long value : snapshot.values) {
        switch (snapshot.type) {
        case SND_CTL_ELEM_TYPE_BOOLEAN:
            enabled = enabled || (value != 0);
            break;

        case SND_CTL_ELEM_TYPE_INTEGER:
            enabled = enabled || (value > snapshot.minimum);
            break;

        case SND_CTL_ELEM_TYPE_ENUMERATED:
            /* Existing setter defines item zero as the disabled state. */
            enabled = enabled || (value != 0);
            break;

        default:
            return -EINVAL;
        }
    }

    *enabled_out = enabled;
    return 0;
}

/*
    Set mic volume using ALSA simple mixer API.

    This works when the element name is something like:

        "Mic"
        "Capture"
        "Internal Mic"
*/
static int set_mic_gain_simple(
    int card,
    const char *mic_element_name,
    int percent
    )
{
    snd_mixer_t *mixer = NULL;
    snd_mixer_elem_t *elem;
    long minv;
    long maxv;
    long raw;
    int err;

    err = open_simple_mixer(card, &mixer);
    if (err < 0)
        return err;

    elem = find_simple_element_exact(mixer, mic_element_name);
    if (!elem) {
        snd_mixer_close(mixer);
        return -ENOENT;
    }

    if (!snd_mixer_selem_has_capture_volume(elem)) {
        snd_mixer_close(mixer);
        return -EINVAL;
    }

    err = snd_mixer_selem_get_capture_volume_range(elem, &minv, &maxv);
    if (err < 0) {
        snd_mixer_close(mixer);
        return err;
    }

    raw = percent_to_raw(minv, maxv, percent);

    err = snd_mixer_selem_set_capture_volume_all(elem, raw);

    if (err == 0) {
        printf("Set simple mixer mic element '%s' to %d%%, raw=%ld, range=[%ld..%ld]\n",
               mic_element_name,
               percent,
               raw,
               minv,
               maxv);
    }

    snd_mixer_close(mixer);
    return err;
}

/*
    Set raw ALSA integer control by exact name.

    This works when the control name is something like:

        "Mic Capture Volume"
        "Capture Volume"
*/
static int set_mic_gain_raw_control(
    int card,
    const char *control_name,
    int percent
    )
{
    char hw_name[32];
    snd_ctl_t *ctl = NULL;
    snd_ctl_elem_list_t *list = NULL;
    int err;
    int count;

    snprintf(hw_name, sizeof(hw_name), "hw:%d", card);

    err = snd_ctl_open(&ctl, hw_name, 0);
    if (err < 0)
        return err;

    err = snd_ctl_elem_list_malloc(&list);
    if (err < 0)
        goto done;

    err = snd_ctl_elem_list(ctl, list);
    if (err < 0)
        goto done;

    count = snd_ctl_elem_list_get_count(list);

    err = snd_ctl_elem_list_alloc_space(list, count);
    if (err < 0)
        goto done;

    err = snd_ctl_elem_list(ctl, list);
    if (err < 0)
        goto done;

    for (int i = 0; i < count; ++i) {
        snd_ctl_elem_id_t *id;
        snd_ctl_elem_info_t *info;
        snd_ctl_elem_value_t *value;
        const char *name;
        snd_ctl_elem_type_t type;
        unsigned int channels;
        long minv;
        long maxv;
        long raw;

        snd_ctl_elem_id_alloca(&id);
        snd_ctl_elem_info_alloca(&info);
        snd_ctl_elem_value_alloca(&value);

        snd_ctl_elem_list_get_id(list, i, id);

        name = snd_ctl_elem_id_get_name(id);
        if (!name || strcmp(name, control_name) != 0)
            continue;

        snd_ctl_elem_info_set_id(info, id);

        err = snd_ctl_elem_info(ctl, info);
        if (err < 0)
            goto done;

        if (!snd_ctl_elem_info_is_writable(info)) {
            err = -EACCES;
            goto done;
        }

        type = snd_ctl_elem_info_get_type(info);
        if (type != SND_CTL_ELEM_TYPE_INTEGER) {
            err = -EINVAL;
            goto done;
        }

        minv = snd_ctl_elem_info_get_min(info);
        maxv = snd_ctl_elem_info_get_max(info);
        raw = percent_to_raw(minv, maxv, percent);

        channels = snd_ctl_elem_info_get_count(info);

        snd_ctl_elem_value_set_id(value, id);

        err = snd_ctl_elem_read(ctl, value);
        if (err < 0)
            goto done;

        for (unsigned int c = 0; c < channels; ++c)
            snd_ctl_elem_value_set_integer(value, c, raw);

        err = snd_ctl_elem_write(ctl, value);

        if (err == 0) {
            printf("Set raw mic control '%s' to %d%%, raw=%ld, range=[%ld..%ld]\n",
                   control_name,
                   percent,
                   raw,
                   minv,
                   maxv);
        }

        goto done;
    }

    err = -ENOENT;

done:
    if (list) {
        snd_ctl_elem_list_free_space(list);
        snd_ctl_elem_list_free(list);
    }

    if (ctl)
        snd_ctl_close(ctl);

    return err;
}

static int set_boolean_simple(int card,
                              const char *element_name,
                              bool enabled)
{
    if (!element_name)
        return -EINVAL;

    snd_mixer_t *mixer = nullptr;
    int err = open_simple_mixer(card, &mixer);
    if (err < 0)
        return err;

    snd_mixer_elem_t *element =
        find_simple_element_exact(mixer, element_name);
    if (!element) {
        snd_mixer_close(mixer);
        return -ENOENT;
    }

    bool changed = false;
    const int value = enabled ? 1 : 0;

    if (snd_mixer_selem_has_capture_switch(element)) {
        err = snd_mixer_selem_set_capture_switch_all(element, value);
        if (err < 0) {
            snd_mixer_close(mixer);
            return err;
        }
        changed = true;
    }

    if (snd_mixer_selem_has_playback_switch(element)) {
        err = snd_mixer_selem_set_playback_switch_all(element, value);
        if (err < 0) {
            snd_mixer_close(mixer);
            return err;
        }
        changed = true;
    }

    snd_mixer_close(mixer);
    return changed ? 0 : -EINVAL;
}

static int set_boolean_raw_control(int card,
                                   const char *control_name,
                                   bool enabled)
{
    if (!control_name)
        return -EINVAL;

    char hw_name[32];
    snprintf(hw_name, sizeof(hw_name), "hw:%d", card);

    snd_ctl_t *control = nullptr;
    snd_ctl_elem_list_t *list = nullptr;
    int err = snd_ctl_open(&control, hw_name, 0);
    if (err < 0)
        return err;

    err = snd_ctl_elem_list_malloc(&list);
    if (err < 0)
        goto done;

    err = snd_ctl_elem_list(control, list);
    if (err < 0)
        goto done;

    {
        const int count = snd_ctl_elem_list_get_count(list);
        err = snd_ctl_elem_list_alloc_space(list, count);
        if (err < 0)
            goto done;
        err = snd_ctl_elem_list(control, list);
        if (err < 0)
            goto done;

        for (int i = 0; i < count; ++i) {
            snd_ctl_elem_id_t *id;
            snd_ctl_elem_info_t *info;
            snd_ctl_elem_value_t *value;
            snd_ctl_elem_id_alloca(&id);
            snd_ctl_elem_info_alloca(&info);
            snd_ctl_elem_value_alloca(&value);
            snd_ctl_elem_list_get_id(list, i, id);

            const char *name = snd_ctl_elem_id_get_name(id);
            if (!name || strcmp(name, control_name) != 0)
                continue;

            snd_ctl_elem_info_set_id(info, id);
            err = snd_ctl_elem_info(control, info);
            if (err < 0)
                goto done;
            if (!snd_ctl_elem_info_is_writable(info)) {
                err = -EACCES;
                goto done;
            }

            snd_ctl_elem_value_set_id(value, id);
            err = snd_ctl_elem_read(control, value);
            if (err < 0)
                goto done;

            const auto type = snd_ctl_elem_info_get_type(info);
            const unsigned int valueCount =
                snd_ctl_elem_info_get_count(info);

            if (type == SND_CTL_ELEM_TYPE_BOOLEAN) {
                for (unsigned int channel = 0;
                     channel < valueCount;
                     ++channel) {
                    snd_ctl_elem_value_set_boolean(
                        value, channel, enabled ? 1 : 0);
                }
            }
            else if (type == SND_CTL_ELEM_TYPE_INTEGER) {
                const long raw = enabled
                    ? snd_ctl_elem_info_get_max(info)
                    : snd_ctl_elem_info_get_min(info);
                for (unsigned int channel = 0;
                     channel < valueCount;
                     ++channel) {
                    snd_ctl_elem_value_set_integer(value, channel, raw);
                }
            }
            else if (type == SND_CTL_ELEM_TYPE_ENUMERATED) {
                const unsigned int itemCount =
                    snd_ctl_elem_info_get_items(info);
                const unsigned int item = enabled ? 1U : 0U;
                if (item >= itemCount) {
                    err = -EINVAL;
                    goto done;
                }
                for (unsigned int channel = 0;
                     channel < valueCount;
                     ++channel) {
                    snd_ctl_elem_value_set_enumerated(
                        value, channel, item);
                }
            }
            else {
                err = -EINVAL;
                goto done;
            }

            err = snd_ctl_elem_write(control, value);
            goto done;
        }
    }

    err = -ENOENT;

done:
    if (list) {
        snd_ctl_elem_list_free_space(list);
        snd_ctl_elem_list_free(list);
    }
    if (control)
        snd_ctl_close(control);
    return err;
}


//---------------------------------------------------------------//

static const char *elem_type_to_string(snd_ctl_elem_type_t type)
{
    switch (type)
    {
    case SND_CTL_ELEM_TYPE_NONE:
        return "NONE";


    case SND_CTL_ELEM_TYPE_BOOLEAN:
        return "BOOLEAN";


    case SND_CTL_ELEM_TYPE_INTEGER:
        return "INTEGER";


    case SND_CTL_ELEM_TYPE_ENUMERATED:
        return "ENUMERATED";


    case SND_CTL_ELEM_TYPE_BYTES:
        return "BYTES";


    case SND_CTL_ELEM_TYPE_IEC958:
        return "IEC958";


    case SND_CTL_ELEM_TYPE_INTEGER64:
        return "INTEGER64";


    default:
        return "UNKNOWN";
    }
}


static void print_element_info(snd_ctl_t *ctl, snd_ctl_elem_id_t *id)
{
    snd_ctl_elem_info_t *info;


    snd_ctl_elem_info_alloca(&info);
    snd_ctl_elem_info_set_id(info, id);


    int err = snd_ctl_elem_info(ctl, info);
    if (err < 0)
    {
        printf(" Could not read element info: %s\n", snd_strerror(err));
        return;
    }


    const char *name = snd_ctl_elem_id_get_name(id);
    snd_ctl_elem_iface_t iface = snd_ctl_elem_id_get_interface(id);
    unsigned int index = snd_ctl_elem_id_get_index(id);
    unsigned int device = snd_ctl_elem_id_get_device(id);
    unsigned int subdevice = snd_ctl_elem_id_get_subdevice(id);


    snd_ctl_elem_type_t type = snd_ctl_elem_info_get_type(info);
    unsigned int count = snd_ctl_elem_info_get_count(info);


    printf(" Element:\n");
    printf(" Name : %s\n", name);
    printf(" Interface : %s\n", snd_ctl_elem_iface_name(iface));
    printf(" Type : %s\n", elem_type_to_string(type));
    printf(" Count : %u\n", count);
    printf(" Index : %u\n", index);
    printf(" Device : %u\n", device);
    printf(" Subdevice : %u\n", subdevice);


    if (type == SND_CTL_ELEM_TYPE_INTEGER)
    {
        long min = snd_ctl_elem_info_get_min(info);
        long max = snd_ctl_elem_info_get_max(info);
        long step = snd_ctl_elem_info_get_step(info);


        printf(" Min : %ld\n", min);
        printf(" Max : %ld\n", max);
        printf(" Step : %ld\n", step);
    }
    else if (type == SND_CTL_ELEM_TYPE_INTEGER64)
    {
        long long min = snd_ctl_elem_info_get_min64(info);
        long long max = snd_ctl_elem_info_get_max64(info);
        long long step = snd_ctl_elem_info_get_step64(info);


        printf(" Min : %lld\n", min);
        printf(" Max : %lld\n", max);
        printf(" Step : %lld\n", step);
    }
    else if (type == SND_CTL_ELEM_TYPE_ENUMERATED)
    {
        unsigned int items = snd_ctl_elem_info_get_items(info);


        printf(" Items : %u\n", items);


        for (unsigned int i = 0; i < items; ++i)
        {
            snd_ctl_elem_info_set_item(info, i);


            err = snd_ctl_elem_info(ctl, info);
            if (err >= 0)
            {
                printf(" [%u] %s\n",
                       i,
                       snd_ctl_elem_info_get_item_name(info));
            }
        }
    }


    printf("\n");
}


static void list_card_elements(int card_number)
{
    char hw_name[32];
    snprintf(hw_name, sizeof(hw_name), "hw:%d", card_number);


    snd_ctl_t *ctl = NULL;


    int err = snd_ctl_open(&ctl, hw_name, 0);
    if (err < 0)
    {
        printf("Could not open control device %s: %s\n",
               hw_name,
               snd_strerror(err));
        return;
    }


    snd_ctl_card_info_t *card_info;
    snd_ctl_card_info_alloca(&card_info);


    err = snd_ctl_card_info(ctl, card_info);
    if (err < 0)
    {
        printf("Could not read card info for %s: %s\n",
               hw_name,
               snd_strerror(err));
        snd_ctl_close(ctl);
        return;
    }


    printf("============================================================\n");
    printf("Card %d\n", card_number);
    printf(" ID : %s\n", snd_ctl_card_info_get_id(card_info));
    printf(" Driver : %s\n", snd_ctl_card_info_get_driver(card_info));
    printf(" Name : %s\n", snd_ctl_card_info_get_name(card_info));
    printf(" Long Name : %s\n", snd_ctl_card_info_get_longname(card_info));
    printf(" Mixer : %s\n", snd_ctl_card_info_get_mixername(card_info));
    printf(" Device : %s\n", hw_name);
    printf("\n");


    snd_ctl_elem_list_t *elem_list;
    snd_ctl_elem_list_alloca(&elem_list);


    /*
First call gets the number of elements.
*/
    err = snd_ctl_elem_list(ctl, elem_list);
    if (err < 0)
    {
        printf("Could not get element count: %s\n", snd_strerror(err));
        snd_ctl_close(ctl);
        return;
    }


    unsigned int elem_count = snd_ctl_elem_list_get_count(elem_list);


    /*
Allocate space for the element IDs, then call again to fill them.
*/
    snd_ctl_elem_list_alloc_space(elem_list, elem_count);


    err = snd_ctl_elem_list(ctl, elem_list);
    if (err < 0)
    {
        printf("Could not get element list: %s\n", snd_strerror(err));
        snd_ctl_elem_list_free_space(elem_list);
        snd_ctl_close(ctl);
        return;
    }


    unsigned int used = snd_ctl_elem_list_get_used(elem_list);


    printf("Control Elements: %u\n\n", used);


    for (unsigned int i = 0; i < used; ++i)
    {
        snd_ctl_elem_id_t *id;


        snd_ctl_elem_id_alloca(&id);
        snd_ctl_elem_list_get_id(elem_list, i, id);


        print_element_info(ctl, id);
    }


    snd_ctl_elem_list_free_space(elem_list);
    snd_ctl_close(ctl);
}



void LinuxListSoundCardsAndElements(void)
{

    int card = -1;
    int err;


    /*
snd_card_next() iterates through ALSA card numbers.
Start with card = -1, then ALSA returns the first card.
*/
    err = snd_card_next(&card);
    if (err < 0)
    {
        fprintf(stderr, "Cannot get first ALSA card: %s\n", snd_strerror(err));
        return ;
    }


    if (card < 0)
    {
        printf("No ALSA sound cards found.\n");
        return ;
    }


    while (card >= 0)
    {
        list_card_elements(card);


        err = snd_card_next(&card);
        if (err < 0)
        {
            fprintf(stderr, "Cannot get next ALSA card: %s\n", snd_strerror(err));
            return ;
        }
    }

}
#endif
