#include "RibbonTracker.h"

#include <stdlib.h>

RibbonTracker::RibbonTracker(
    const RibbonTrackerConfig &config,
    int initialPitchRaw
) : config_(config),
    acceptedRaw_(initialPitchRaw),
    previousRaw_(initialPitchRaw),
    downwardTrendStartRaw_(initialPitchRaw) {
    if (config_.lookbackSamples < 1) {
        config_.lookbackSamples = 1;
    } else if (config_.lookbackSamples > MAX_LOOKBACK_SAMPLES) {
        config_.lookbackSamples = MAX_LOOKBACK_SAMPLES;
    }
    if (config_.pressConfirmSamples < 1) {
        config_.pressConfirmSamples = 1;
    }
}

RibbonTrackerResult RibbonTracker::result() const {
    const bool releaseCandidate = state_ == State::ReleaseCandidate;
    return {
        acceptedRaw_,
        state_ != State::Idle,
        releaseCandidate && !lookbackReleased_,
        releaseCandidate
    };
}

void RibbonTracker::resetDownwardTrend() {
    downwardTrendStartRaw_ = previousRaw_;
    downwardTrendSamples_ = 0;
}

void RibbonTracker::clearPending() {
    pendingHead_ = 0;
    pendingCount_ = 0;
    stableCandidateSamples_ = 0;
    lookbackReleased_ = false;
}

void RibbonTracker::pushPending(int raw) {
    const size_t capacity = MAX_LOOKBACK_SAMPLES + 1;
    const size_t tail = (pendingHead_ + pendingCount_) % capacity;
    pending_[tail] = raw;
    ++pendingCount_;
}

int RibbonTracker::popPending() {
    const size_t capacity = MAX_LOOKBACK_SAMPLES + 1;
    const int raw = pending_[pendingHead_];
    pendingHead_ = (pendingHead_ + 1) % capacity;
    --pendingCount_;
    return raw;
}

RibbonTrackerResult RibbonTracker::update(int raw) {
    if (state_ == State::Idle) {
        previousRaw_ = raw;
        resetDownwardTrend();

        if (raw >= config_.pressOnThreshold) {
            ++pressCandidateSamples_;
            if (pressCandidateSamples_ >= config_.pressConfirmSamples) {
                state_ = State::Tracking;
                acceptedRaw_ = raw;
                pressCandidateSamples_ = 0;
            }
        } else {
            pressCandidateSamples_ = 0;
        }

        return result();
    }

    if (raw <= config_.pressOffThreshold) {
        state_ = State::Idle;
        pressCandidateSamples_ = 0;
        previousRaw_ = raw;
        resetDownwardTrend();
        clearPending();
        return result();
    }

    if (state_ == State::Tracking) {
        const int downwardStep = previousRaw_ - raw;

        if (downwardStep > config_.downwardNoiseFloor) {
            if (downwardTrendSamples_ == 0) {
                downwardTrendStartRaw_ = previousRaw_;
            }
            ++downwardTrendSamples_;
        } else {
            resetDownwardTrend();
        }

        const int cumulativeDrop = downwardTrendStartRaw_ - raw;
        if (
            downwardTrendSamples_ > 0 &&
            cumulativeDrop >= config_.releaseDropThreshold
        ) {
            state_ = State::ReleaseCandidate;
            clearPending();
            pushPending(raw);
        } else {
            acceptedRaw_ = raw;
        }

        previousRaw_ = raw;
        return result();
    }

    const int upwardStep = raw - previousRaw_;
    if (upwardStep >= config_.upwardRecoveryThreshold) {
        state_ = State::Tracking;
        acceptedRaw_ = raw;
        previousRaw_ = raw;
        resetDownwardTrend();
        clearPending();
        return result();
    }

    if (abs(raw - previousRaw_) <= config_.downwardNoiseFloor) {
        ++stableCandidateSamples_;
    } else {
        stableCandidateSamples_ = 0;
    }

    pushPending(raw);
    if (pendingCount_ > config_.lookbackSamples) {
        acceptedRaw_ = popPending();
        lookbackReleased_ = true;
    }

    if (stableCandidateSamples_ >= config_.lookbackSamples) {
        state_ = State::Tracking;
        acceptedRaw_ = raw;
        previousRaw_ = raw;
        resetDownwardTrend();
        clearPending();
        return result();
    }

    previousRaw_ = raw;
    return result();
}
