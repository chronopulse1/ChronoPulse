#ifndef MICROPHONECONTROL_H
#define MICROPHONECONTROL_H

#include <QByteArray>
#include <QString>

class MainWindow;

/*
 * Cross-platform microphone-control API.
 *
 * ControlMicrophone() selects the capture device using QAudioDevice::id() when
 * available, with an exact unique description as a conservative fallback.
 * All remaining functions act only on that selected device.  Passing the ID
 * prevents duplicate friendly names from hiding or controlling the wrong
 * endpoint.
 *
 * Gain values use Qt's normalized 0.0-to-1.0 scale.  SetGain() clamps its
 * input to that range.  GetGain() returns -1.0f when gain is unsupported or
 * cannot be read; callers should normally check MicrophoneHasGain() first.
 * Boolean getters return false for both "disabled" and "unsupported", so use
 * the corresponding MicrophoneHas...() function when that distinction matters.
 *
 * The AGC spelling is retained intentionally because it is part of the public
 * ChronoPulse API requested for this release.
 */

/* Internal integration hook used to route platform callbacks to MainWindow. */
void SetMicrophoneCallbackContext(MainWindow *window);

bool ControlMicrophone(QString Name,
                       const QByteArray& DeviceId = QByteArray());

bool MicrophoneHasGain();
bool MicrophoneHasAGC();
bool MicrophoneHasEnhancements();

bool SetGain(float gain);
bool SetMicrophoneAGC(bool enabled);
bool SetMicrophoneEnhancements(bool enabled);

float GetGain();
bool GetMicrophoneAGC();
bool GetMicrophoneEnhancements();

/*
 * Outcome of an unconditional processing-state write.
 *
 * The distinction matters for measurement provenance: a run whose capture path
 * could not be forced to an unprocessed state is not equivalent to one where
 * the operating system has no such control at all.
 */
enum class MicrophoneProcessingWrite
{
    Applied,        /* The operating system accepted the write.            */
    Failed,         /* A write was attempted and rejected.                 */
    NotApplicable   /* This platform or endpoint exposes no such control.  */
};

/*
 * Request that operating-system audio enhancements be disabled for the selected
 * microphone, without first testing whether a control was detected.
 *
 * This is deliberately separate from SetMicrophoneEnhancements(), which is
 * gated on MicrophoneHasEnhancements() and drives the user-facing selector.
 * Capability detection is a read, and on Windows the property being read does
 * not exist until something writes it: an endpoint left in a Windows default
 * effects mode reports no control, which would suppress the very write that
 * creates the control. Measurement integrity cannot depend on that ordering,
 * so the Live capture path issues the write unconditionally and reports what
 * the operating system did with it.
 */
MicrophoneProcessingWrite ForceMicrophoneEnhancementsOff();

/*
 * Diagnostic-only snapshot of the operating-system audio-enhancements state
 * for the currently controlled microphone.  It performs no write, changes no
 * cached capability, and exists solely so that a failed or absent enhancements
 * control leaves evidence in the application log.  Platforms with no
 * enhancements property model return a short explanatory string.
 */
QString MicrophoneEnhancementsDiagnostics();

void ReleaseMicrophone();

#endif // MICROPHONECONTROL_H
