#pragma once

#include <stddef.h>

struct RibbonTrackerConfig {
    int pressOnThreshold;
    int pressOffThreshold;
    int downwardNoiseFloor;
    int releaseDropThreshold;
    int upwardRecoveryThreshold;
    size_t lookbackSamples;
    size_t pressConfirmSamples;
};

struct RibbonTrackerResult {
    int pitchRaw;
    bool gate;
    bool pitchFrozen;
    bool releaseCandidate;
};

class RibbonTracker {
public:
    explicit RibbonTracker(
        const RibbonTrackerConfig &config,
        int initialPitchRaw = 0
    );

    RibbonTrackerResult update(int raw);

private:
    enum class State {
        Idle,
        Tracking,
        ReleaseCandidate
    };

    static constexpr size_t MAX_LOOKBACK_SAMPLES = 16;

    RibbonTrackerResult result() const;
    void resetDownwardTrend();
    void clearPending();
    void pushPending(int raw);
    int popPending();

    RibbonTrackerConfig config_;
    State state_ = State::Idle;
    int acceptedRaw_ = 0;
    int previousRaw_ = 0;
    int downwardTrendStartRaw_ = 0;
    size_t downwardTrendSamples_ = 0;
    size_t stableCandidateSamples_ = 0;
    size_t pressCandidateSamples_ = 0;
    bool lookbackReleased_ = false;
    int pending_[MAX_LOOKBACK_SAMPLES + 1] = {};
    size_t pendingHead_ = 0;
    size_t pendingCount_ = 0;
};
