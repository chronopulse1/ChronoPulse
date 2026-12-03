#ifndef TRACEVIEWPORT_H
#define TRACEVIEWPORT_H

#include <algorithm>
#include <cmath>

namespace WatchAnalysis
{
/**
 * Navigation in recording-relative seconds, independent of plotted samples.
 * A pan holds its location through live updates. Returning to the right edge
 * resumes following. Full Record follows the complete growing timeline until
 * the user explicitly zooms; a fixed duration controls only the visible width.
 */
class TraceViewport
{
public:
    void reset()
    {
        mExtent = 1.0;
        mLower = 0.0;
        mUpper = 1.0;
        selectDuration(mSelectedDuration);
    }
    void selectDuration(double seconds)
    {
        mSelectedDuration = seconds;
        mFitRecord = seconds <= 0.0;
        mFollowLatest = true;
        mWidth = mFitRecord ? mExtent : std::max(1.0, seconds);
        fitLatest();
    }
    void setExtent(double seconds)
    {
        mExtent = std::isfinite(seconds) ? std::max(1.0, seconds) : 1.0;
        if (mFollowLatest)
            fitLatest();
        else
            clamp(mLower, mWidth);
    }
    void navigate(double lower, double upper)
    {
        if (!std::isfinite(lower) || !std::isfinite(upper) || upper <= lower)
            return;
        mFitRecord = false;
        mWidth = std::clamp(upper - lower, 1.0, mExtent);
        clamp(lower, mWidth);
        mFollowLatest = std::abs(mUpper - mExtent) < 1e-6;
    }
    void latest() { mFollowLatest = true; fitLatest(); }
    double lower() const { return mLower; }
    double upper() const { return mUpper; }
    double extent() const { return mExtent; }
    double width() const { return mUpper - mLower; }
    bool followsLatest() const { return mFollowLatest; }
private:
    void fitLatest()
    {
        const double width = mFitRecord ? mExtent : std::min(mWidth, mExtent);
        clamp(mExtent - width, width);
    }
    void clamp(double lower, double width)
    {
        width = std::clamp(width, 1.0, mExtent);
        mLower = std::clamp(lower, 0.0, mExtent - width);
        mUpper = mLower + width;
    }
    double mSelectedDuration = -1.0;
    double mExtent = 1.0;
    double mWidth = 1.0;
    double mLower = 0.0;
    double mUpper = 1.0;
    bool mFitRecord = true;
    bool mFollowLatest = true;
};
} // namespace WatchAnalysis
#endif // TRACEVIEWPORT_H
