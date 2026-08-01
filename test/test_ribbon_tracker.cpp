#include "RibbonTracker.h"

#include <assert.h>

namespace {

constexpr RibbonTrackerConfig TEST_CONFIG = {
    80,
    40,
    6,
    32,
    12,
    4,
    1
};

constexpr RibbonTrackerConfig CONFIRMED_PRESS_CONFIG = {
    80,
    40,
    6,
    32,
    12,
    4,
    3
};

void testIdleAndPressHysteresis() {
    RibbonTracker tracker(TEST_CONFIG);

    assert(!tracker.update(0).gate);
    assert(!tracker.update(79).gate);

    const RibbonTrackerResult pressed = tracker.update(80);
    assert(pressed.gate);
    assert(pressed.pitchRaw == 80);

    assert(tracker.update(41).gate);
    assert(!tracker.update(40).gate);
}

void testReleaseFreezesPitchBeforeTransient() {
    RibbonTracker tracker(TEST_CONFIG);

    tracker.update(2000);
    tracker.update(2050);

    const RibbonTrackerResult candidate = tracker.update(1800);
    assert(candidate.gate);
    assert(candidate.releaseCandidate);
    assert(candidate.pitchFrozen);
    assert(candidate.pitchRaw == 2050);

    assert(tracker.update(900).pitchRaw == 2050);
    assert(tracker.update(300).pitchRaw == 2050);

    const RibbonTrackerResult released = tracker.update(20);
    assert(!released.gate);
    assert(released.pitchRaw == 2050);
}

void testReleaseNearLowEnd() {
    RibbonTracker tracker(TEST_CONFIG);

    tracker.update(100);
    const RibbonTrackerResult candidate = tracker.update(60);
    assert(candidate.releaseCandidate);
    assert(candidate.pitchRaw == 100);

    const RibbonTrackerResult released = tracker.update(30);
    assert(!released.gate);
    assert(released.pitchRaw == 100);
}

void testDownwardSlideContinuesAfterLookback() {
    RibbonTracker tracker(TEST_CONFIG);

    tracker.update(2200);
    assert(tracker.update(2100).pitchRaw == 2200);
    assert(tracker.update(2000).pitchRaw == 2200);
    assert(tracker.update(1900).pitchRaw == 2200);
    assert(tracker.update(1800).pitchRaw == 2200);

    const RibbonTrackerResult delayed = tracker.update(1700);
    assert(delayed.gate);
    assert(delayed.releaseCandidate);
    assert(!delayed.pitchFrozen);
    assert(delayed.pitchRaw == 2100);

    assert(tracker.update(1600).pitchRaw == 2000);
}

void testUpwardReversalCancelsFreeze() {
    RibbonTracker tracker(TEST_CONFIG);

    tracker.update(2000);
    assert(tracker.update(1800).releaseCandidate);

    const RibbonTrackerResult recovered = tracker.update(1900);
    assert(recovered.gate);
    assert(!recovered.releaseCandidate);
    assert(recovered.pitchRaw == 1900);
}

void testSmallMovementsAreNotFrozen() {
    RibbonTracker tracker(TEST_CONFIG);

    tracker.update(2000);
    assert(tracker.update(1995).pitchRaw == 1995);
    assert(tracker.update(1990).pitchRaw == 1990);
    assert(tracker.update(1998).pitchRaw == 1998);
}

void testGradualReleaseUsesCumulativeDrop() {
    RibbonTracker tracker(TEST_CONFIG);

    tracker.update(1000);
    assert(!tracker.update(988).releaseCandidate);
    assert(!tracker.update(976).releaseCandidate);

    const RibbonTrackerResult candidate = tracker.update(964);
    assert(candidate.releaseCandidate);
    assert(candidate.pitchRaw == 976);

    tracker.update(500);
    tracker.update(100);
    const RibbonTrackerResult released = tracker.update(20);
    assert(!released.gate);
    assert(released.pitchRaw == 976);
}

void testRepressStartsAtNewPosition() {
    RibbonTracker tracker(TEST_CONFIG);

    tracker.update(2000);
    tracker.update(20);

    const RibbonTrackerResult repressed = tracker.update(1500);
    assert(repressed.gate);
    assert(repressed.pitchRaw == 1500);
}

void testPressRequiresConsecutiveSamplesWhenConfigured() {
    RibbonTracker tracker(CONFIRMED_PRESS_CONFIG);

    assert(!tracker.update(100).gate);
    assert(!tracker.update(0).gate);
    assert(!tracker.update(100).gate);
    assert(!tracker.update(100).gate);

    const RibbonTrackerResult pressed = tracker.update(100);
    assert(pressed.gate);
    assert(pressed.pitchRaw == 100);
}

}  // namespace

int main() {
    testIdleAndPressHysteresis();
    testReleaseFreezesPitchBeforeTransient();
    testReleaseNearLowEnd();
    testDownwardSlideContinuesAfterLookback();
    testUpwardReversalCancelsFreeze();
    testSmallMovementsAreNotFrozen();
    testGradualReleaseUsesCumulativeDrop();
    testRepressStartsAtNewPosition();
    testPressRequiresConsecutiveSamplesWhenConfigured();
    return 0;
}
