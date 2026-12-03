#include "SignalScopeTimegrapherFourQImageAdapter.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <vector>

namespace signalscope {


void SignalScopeTimegrapherFourQImageAdapter::clearPacketAssemblyState() {
    m_pcmBuffer.clear();
    m_pcmBufferFirstSampleIndex = 0;
    m_havePcmBuffer = false;
    m_eventBuffer.clear();
}

bool SignalScopeTimegrapherFourQImageAdapter::appendRawPcmWindow(
    const float *pcm,
    qsizetype sampleCount,
    std::uint64_t firstSampleIndex) {
    if (!pcm || sampleCount <= 0) {
        return false;
    }

    const std::uint64_t newStart = firstSampleIndex;
    const std::uint64_t newEnd =
        firstSampleIndex + static_cast<std::uint64_t>(sampleCount);

    if (!m_havePcmBuffer || m_pcmBuffer.empty()) {
        m_pcmBuffer.assign(pcm, pcm + sampleCount);
        m_pcmBufferFirstSampleIndex = firstSampleIndex;
        m_havePcmBuffer = true;
        return false;
    }

    const std::uint64_t curStart = m_pcmBufferFirstSampleIndex;
    const std::uint64_t curEnd =
        curStart + static_cast<std::uint64_t>(m_pcmBuffer.size());

    /*
        Detect discontinuities and reset.

        This fixes the "screens stop updating after a jump" problem. A jump can
        happen when capture restarts, a file seek occurs, the detector resets,
        or released sample indexes no longer form one continuous timeline.

        Any forward gap or backward jump invalidates the packet buffer and the
        old A/C events. Clear both and start fresh from the new block.
    */
    if (newStart > curEnd || newEnd <= curStart) {
        clearPacketAssemblyState();
        m_adapter.resetDisplays();

        m_pcmBuffer.assign(pcm, pcm + sampleCount);
        m_pcmBufferFirstSampleIndex = firstSampleIndex;
        m_havePcmBuffer = true;
        return true;
    }

    if (newEnd <= curEnd) {
        return false; /* fully overlapped/repeated */
    }

    const std::uint64_t overlap = curEnd - newStart;
    const std::size_t inputCount = static_cast<std::size_t>(sampleCount);
    const std::size_t appendOffset = static_cast<std::size_t>(
        std::min<std::uint64_t>(overlap,
                                static_cast<std::uint64_t>(inputCount)));
    const std::size_t appendCount = inputCount - appendOffset;

    if (appendCount == 0) {
        return false;
    }

    /*
        Grow the destination first, then copy into the newly created tail.

        GCC 14 can emit a false -Wstringop-overflow warning for
        vector::insert(end(), rawPointerBegin, rawPointerEnd) even though the
        source offset above is clamped to inputCount.  Using an explicitly
        sized destination also makes the capacity arithmetic visible and
        avoids signed raw-pointer range analysis in libstdc++.
    */
    const std::size_t oldSize = m_pcmBuffer.size();
    if (appendCount > m_pcmBuffer.max_size() - oldSize) {
        clearPacketAssemblyState();
        m_adapter.resetDisplays();
        return true;
    }

    m_pcmBuffer.resize(oldSize + appendCount);
    std::memcpy(m_pcmBuffer.data() + oldSize,
                pcm + appendOffset,
                appendCount * sizeof(float));
    return false;
}

void SignalScopeTimegrapherFourQImageAdapter::appendDisplayEvents(
    const std::vector<DisplayEvent> &events) {
    for (const DisplayEvent &ev : events) {
        m_eventBuffer.push_back(ev);
    }

    std::sort(m_eventBuffer.begin(),
              m_eventBuffer.end(),
              [](const DisplayEvent &a, const DisplayEvent &b) {
                  if (a.sampleIndex != b.sampleIndex) {
                      return a.sampleIndex < b.sampleIndex;
                  }
                  return static_cast<int>(a.type) < static_cast<int>(b.type);
              });

    m_eventBuffer.erase(
        std::unique(m_eventBuffer.begin(),
                    m_eventBuffer.end(),
                    [](const DisplayEvent &a, const DisplayEvent &b) {
                        return a.sampleIndex == b.sampleIndex && a.type == b.type;
                    }),
        m_eventBuffer.end());
}

bool SignalScopeTimegrapherFourQImageAdapter::tryEmitAssembledPackets(
    QString *errorMessage) {
    if (!m_packetOptions.enabled) {
        return true;
    }

    const int beatCount = std::max(1, m_packetOptions.packetBeatCount);
    const int advanceBeats = std::max(1, m_packetOptions.packetAdvanceBeats);

    /*
        UI responsiveness rule.

        Emit at most one assembled packet per appendResult() call. Earlier
        versions could emit several packets in one UI-cycle after a time-range
        or zoom change. That made button clicks look like a hang because the UI
        thread could spend too long processing/rendering old buffered packets.
    */
    {
        std::vector<std::uint64_t> aSamples;
        aSamples.reserve(m_eventBuffer.size());
        for (const DisplayEvent &ev : m_eventBuffer) {
            if (ev.type == WatchEventType::A) {
                aSamples.push_back(ev.sampleIndex);
            }
        }

        if (!m_havePcmBuffer || aSamples.empty()) {
            return true;
        }

        const std::uint64_t bufStart = m_pcmBufferFirstSampleIndex;
        const std::uint64_t bufEnd = bufStart + static_cast<std::uint64_t>(m_pcmBuffer.size());
        const double sampleRateHz = double(std::max(1.0, m_adapter.sampleRateHz()));

        std::uint64_t packetStart = 0;
        std::uint64_t packetEnd = 0;
        std::uint64_t keepFrom = 0;

        if (m_packetOptions.fixedVisibleTimeWindowEnabled &&
            m_packetOptions.fixedVisibleTimeMs > 0.0) {
            if (aSamples.size() < 1) {
                return true;
            }

            packetStart = aSamples[0];
            const std::uint64_t visibleSamples = static_cast<std::uint64_t>(std::llround(
                std::max(1.0, m_packetOptions.fixedVisibleTimeMs) * sampleRateHz / 1000.0));
            packetEnd = packetStart + std::max<std::uint64_t>(1, visibleSamples);

            if (packetStart < bufStart) {
                packetStart = bufStart;
            }

            if (packetEnd > bufEnd || packetEnd <= packetStart) {
                return true;
            }

            if (aSamples.size() > static_cast<std::size_t>(advanceBeats)) {
                keepFrom = aSamples[advanceBeats];
            } else {
                /*
                    Important progress rule.

                    In a fixed visible window, especially after zooming in, the
                    packet can be complete with only one A event in the buffer.
                    The old code set keepFrom = packetStart in that case, which
                    meant the buffer was not trimmed and the for(;;) loop
                    emitted the exact same packet forever. That appeared as a
                    UI/display hang when changing zoom.

                    Move past the emitted fixed window when no next A exists.
                */
                keepFrom = packetEnd;
            }
        } else {
            if (static_cast<int>(aSamples.size()) < beatCount + 1) {
                return true;
            }

            const std::uint64_t anchorA0 = aSamples[0];
            const std::uint64_t anchorAEnd = aSamples[beatCount];

            const double beatPeriodSeconds =
                (m_lastBeatPeriodSeconds > 0.0) ? m_lastBeatPeriodSeconds : 0.0;

            const std::uint64_t preRollSamples = static_cast<std::uint64_t>(std::llround(
                std::max(0.0, m_packetOptions.preRollBeatFraction) *
                beatPeriodSeconds * sampleRateHz));
            const std::uint64_t postRollSamples = static_cast<std::uint64_t>(std::llround(
                std::max(0.0, m_packetOptions.postRollBeatFraction) *
                beatPeriodSeconds * sampleRateHz));

            packetStart = (anchorA0 > preRollSamples) ? (anchorA0 - preRollSamples) : 0;
            packetEnd = anchorAEnd + postRollSamples;

            if (packetStart < bufStart) {
                packetStart = bufStart;
            }

            if (packetEnd > bufEnd || packetEnd <= packetStart) {
                return true;
            }

            const std::uint64_t nextAStart = aSamples[advanceBeats];
            const std::uint64_t keepPreRollSamples = preRollSamples;
            keepFrom = (nextAStart > keepPreRollSamples) ? (nextAStart - keepPreRollSamples) : 0;
        }

        const std::size_t offset = static_cast<std::size_t>(packetStart - bufStart);
        const qsizetype count = static_cast<qsizetype>(packetEnd - packetStart);
        if (offset + static_cast<std::size_t>(count) > m_pcmBuffer.size()) {
            return true;
        }

        std::vector<DisplayEvent> packetEvents;
        for (const DisplayEvent &ev : m_eventBuffer) {
            if (ev.sampleIndex >= packetStart && ev.sampleIndex < packetEnd) {
                packetEvents.push_back(ev);
            }
        }

        if (!m_adapter.processReleasedRawPcmPacket(
                m_pcmBuffer.data() + offset,
                count,
                packetStart,
                packetEvents.empty() ? nullptr : packetEvents.data(),
                static_cast<qsizetype>(packetEvents.size()),
                errorMessage)) {
            return false;
        }

        if (keepFrom <= bufStart) {
            /*
                Last-resort progress protection. This should not be needed
                during normal operation, but it prevents a repeated-packet loop
                from ever freezing the display.
            */
            keepFrom = std::min<std::uint64_t>(packetEnd, bufEnd);
        }

        if (keepFrom > bufStart && keepFrom <= bufEnd) {
            const std::size_t trim = static_cast<std::size_t>(keepFrom - bufStart);
            m_pcmBuffer.erase(m_pcmBuffer.begin(),
                              m_pcmBuffer.begin() + static_cast<std::ptrdiff_t>(trim));
            m_pcmBufferFirstSampleIndex = keepFrom;
            m_havePcmBuffer = !m_pcmBuffer.empty();
        } else if (keepFrom > bufEnd) {
            m_pcmBuffer.clear();
            m_havePcmBuffer = false;
            m_pcmBufferFirstSampleIndex = keepFrom;
        }

        m_eventBuffer.erase(
            std::remove_if(m_eventBuffer.begin(),
                           m_eventBuffer.end(),
                           [&](const DisplayEvent &ev) { return ev.sampleIndex < keepFrom; }),
            m_eventBuffer.end());

        return true;
    }
}


void SignalScopeTimegrapherFourQImageAdapter::setFixedVisibleTimeMs(double visibleTimeMs) {
    const double clamped = std::max(1.0, visibleTimeMs);

    if (std::abs(m_packetOptions.fixedVisibleTimeMs - clamped) < 0.001 &&
        m_packetOptions.fixedVisibleTimeWindowEnabled) {
        return;
    }

    m_packetOptions.fixedVisibleTimeWindowEnabled = true;
    m_packetOptions.fixedVisibleTimeMs = clamped;

    /*
        A time-range change changes how packets are assembled. Clear stale
        buffered PCM/events so the next detector release starts a clean packet
        at the new visible time.

        Do not reset/redraw all displays here. That was too heavy to do inside
        a UI button path and could look like a hang. The next appended packet
        redraws the active images at the new X scale.
    */
    clearPacketAssemblyState();
    m_adapter.setFixedVisibleTimeMs(clamped);
}

void SignalScopeTimegrapherFourQImageAdapter::setOptions(const Options &options) {
    m_adapter.setOptions(options);
}

void SignalScopeTimegrapherFourQImageAdapter::setColorTheme(
    const SignalScopeColorTheme &theme) {
    m_adapter.setColorTheme(theme);
}

void SignalScopeTimegrapherFourQImageAdapter::attachWidgets(
    SignalScopeQImageWidget *rawWidget,
    SignalScopeQImageWidget *smoothedWidget,
    SignalScopeQImageWidget *eventEnhancedWidget,
    SignalScopeQImageWidget *rectifiedEventEnhancedWidget) {
    m_adapter.attachWidgets(rawWidget,
                            smoothedWidget,
                            eventEnhancedWidget,
                            rectifiedEventEnhancedWidget);
}

bool SignalScopeTimegrapherFourQImageAdapter::reset(double sampleRateHz,
                                                    QString *errorMessage) {
    clearPacketAssemblyState();
    return m_adapter.reset(sampleRateHz, errorMessage);
}

bool SignalScopeTimegrapherFourQImageAdapter::setSampleRateHz(
    double sampleRateHz,
    QString *errorMessage) {
    clearPacketAssemblyState();
    return m_adapter.setSampleRateHz(sampleRateHz, errorMessage);
}

void SignalScopeTimegrapherFourQImageAdapter::resetDisplays() {
    clearPacketAssemblyState();
    m_adapter.resetDisplays();
}

bool SignalScopeTimegrapherFourQImageAdapter::appendResult(
    const tg_result_t &result,
    QString *errorMessage) {
    if (result.processed_pcm_raw_len == 0) {
        return true;
    }

    if (!result.processed_pcm_raw) {
        if (errorMessage) {
            *errorMessage =
                QStringLiteral("tg_result_t.processed_pcm_raw is null while processed_pcm_raw_len is non-zero.");
        }
        return false;
    }

    /*
        The raw PCM window and envelope window should be aligned 1:1 in
        TimeGrapher v11.7/V5.8. Do not fail if the envelope length is not
        available, but do catch mismatches when both are present.
    */
    if (result.processed_pcm_len != 0 &&
        result.processed_pcm_raw_len != result.processed_pcm_len) {
        if (errorMessage) {
            *errorMessage =
                QStringLiteral("tg_result_t processed_pcm_raw_len does not match processed_pcm_len.");
        }
        return false;
    }

    if (result.processed_pcm_raw_len >
        static_cast<size_t>(std::numeric_limits<qsizetype>::max())) {
        if (errorMessage) {
            *errorMessage =
                QStringLiteral("tg_result_t.processed_pcm_raw_len is too large for this Qt build.");
        }
        return false;
    }


    /*
        In A-triggered mode, one 1 ms/column display often leaves most of a
        wide QImage blank because a watch beat may only be 83-333 ms long.
        Use the detector's beat period to fit one A-to-A window across each
        QImage width, so the packet stays synchronized and fills the screen.
    */
    double triggerWindowSeconds = result.measured_period_s;
    if (triggerWindowSeconds <= 0.0 && result.detected_bph > 0) {
        triggerWindowSeconds = 3600.0 / double(result.detected_bph);
    }

    if (triggerWindowSeconds > 0.0) {
        m_lastBeatPeriodSeconds = triggerWindowSeconds;

        /*
            The four-image adapter currently interprets setTriggeredWindowSeconds()
            as the beat period, then multiplies internally by
            Options::triggerWindowBeatCount. When packet assembly adds pre/post
            roll, scale the supplied beat period so the effective horizontal
            window matches the assembled packet width.
        */
        double effectiveWindowBeatCount = 1.0;
        const auto &adapterOpt = m_adapter.options();
        if (adapterOpt.triggerWindowBeatCount > 0.0) {
            effectiveWindowBeatCount =
                adapterOpt.triggerWindowBeatCount;
        }

        if (m_packetOptions.enabled) {
            effectiveWindowBeatCount =
                std::max(1, m_packetOptions.packetBeatCount) +
                std::max(0.0, m_packetOptions.preRollBeatFraction) +
                std::max(0.0, m_packetOptions.postRollBeatFraction);
        }

        const double adjustedBeatPeriodSeconds =
            triggerWindowSeconds *
            (effectiveWindowBeatCount /
             std::max(1.0, adapterOpt.triggerWindowBeatCount));

        m_adapter.setTriggeredWindowSeconds(adjustedBeatPeriodSeconds);
    }

    std::vector<DisplayEvent> displayEvents;
    if (result.events && result.num_events > 0) {
        displayEvents.reserve(result.num_events);
        for (size_t i = 0; i < result.num_events; ++i) {
            const tg_event_t &ev = result.events[i];
            DisplayEvent out;
            out.sampleIndex = ev.sample_index;

            switch (ev.type) {
            case TG_EVENT_A:
                out.type = WatchEventType::A;
                displayEvents.push_back(out);
                break;
            case TG_EVENT_C:
                out.type = WatchEventType::C;
                displayEvents.push_back(out);
                break;
            default:
                break;
            }
        }
    }

    if (!m_packetOptions.enabled) {
        return m_adapter.processReleasedRawPcmPacket(
            result.processed_pcm_raw,
            static_cast<qsizetype>(result.processed_pcm_raw_len),
            result.processed_pcm_start_sample,
            displayEvents.empty() ? nullptr : displayEvents.data(),
            static_cast<qsizetype>(displayEvents.size()),
            errorMessage);
    }

    const bool didResetForJump = appendRawPcmWindow(
        result.processed_pcm_raw,
        static_cast<qsizetype>(result.processed_pcm_raw_len),
        result.processed_pcm_start_sample);

    if (didResetForJump) {
        /*
            The packet/event buffers were cleared. Only append events that
            belong to the new block.
        */
    }

    appendDisplayEvents(displayEvents);
    return tryEmitAssembledPackets(errorMessage);
}

bool SignalScopeTimegrapherFourQImageAdapter::setEventEnhancedAUs(
    float aUs,
    QString *errorMessage) {
    return m_adapter.setEventEnhancedAUs(aUs, errorMessage);
}

bool SignalScopeTimegrapherFourQImageAdapter::setEventEnhancedAlgorithm(
    EventEnhancedAlgorithm algorithm,
    QString *errorMessage) {
    return m_adapter.setEventEnhancedAlgorithm(algorithm, errorMessage);
}

} // namespace signalscope
