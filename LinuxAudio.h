#ifndef LINUXAUDIO_H
#define LINUXAUDIO_H

#include <QtGlobal>
#if defined(Q_OS_LINUX)
#include "MicrophoneControl.h"

/* Diagnostic helper retained for ALSA device/control discovery. */
void LinuxListSoundCardsAndElements(void);
#endif

#endif // LINUXAUDIO_H
