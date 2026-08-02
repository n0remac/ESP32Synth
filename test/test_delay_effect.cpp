#include "DelayEffect.h"

#include <assert.h>
#include <math.h>

namespace {

constexpr int SAMPLE_RATE = 44100;

void testBypassIsDry() {
    DelayEffect delay(SAMPLE_RATE);
    const float output = delay.process(0.35F, false, 100.0F, 0.5F, 1.0F);
    assert(fabsf(output - 0.35F) < 0.00001F);
}

void testImpulseAppearsAtRequestedTime() {
    DelayEffect delay(SAMPLE_RATE);
    constexpr int delaySamples = 4410;

    for (int sample = 0; sample < delaySamples; ++sample) {
        const float input = sample == 0 ? 0.5F : 0.0F;
        const float output = delay.process(
            input,
            true,
            100.0F,
            0.0F,
            1.0F
        );
        assert(fabsf(output) < 0.0001F);
    }

    const float echo = delay.process(0.0F, true, 100.0F, 0.0F, 1.0F);
    assert(fabsf(echo - 0.5F) < 0.001F);
}

void testFeedbackDecays() {
    DelayEffect delay(SAMPLE_RATE);
    constexpr int delaySamples = 441;
    float firstEcho = 0.0F;
    float secondEcho = 0.0F;

    for (int sample = 0; sample <= delaySamples * 2; ++sample) {
        const float output = delay.process(
            sample == 0 ? 0.5F : 0.0F,
            true,
            10.0F,
            0.5F,
            1.0F
        );
        if (sample == delaySamples) {
            firstEcho = output;
        } else if (sample == delaySamples * 2) {
            secondEcho = output;
        }
    }

    assert(firstEcho > 0.49F);
    assert(secondEcho > 0.20F);
    assert(secondEcho < firstEcho);
}

void testResetClearsTail() {
    DelayEffect delay(SAMPLE_RATE);
    delay.process(0.8F, true, 10.0F, 0.8F, 1.0F);
    delay.reset();

    for (int sample = 0; sample < 1000; ++sample) {
        const float output = delay.process(
            0.0F,
            true,
            10.0F,
            0.8F,
            1.0F
        );
        assert(fabsf(output) < 0.0001F);
    }
}

}  // namespace

int main() {
    testBypassIsDry();
    testImpulseAppearsAtRequestedTime();
    testFeedbackDecays();
    testResetClearsTail();
    return 0;
}
