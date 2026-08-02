#include "ReverbEffect.h"

#include <assert.h>
#include <math.h>

namespace {

constexpr int SAMPLE_RATE = 44100;

void testBypassIsDry() {
    ReverbEffect reverb(SAMPLE_RATE);
    const float output = reverb.process(
        0.35F,
        false,
        0.5F,
        0.5F,
        1.0F
    );
    assert(fabsf(output - 0.35F) < 0.00001F);
}

void testImpulseCreatesStableTail() {
    ReverbEffect reverb(SAMPLE_RATE);
    float tailEnergy = 0.0F;
    float maximumMagnitude = 0.0F;

    for (int sample = 0; sample < SAMPLE_RATE * 3; ++sample) {
        const float output = reverb.process(
            sample == 0 ? 0.8F : 0.0F,
            true,
            0.75F,
            0.35F,
            1.0F
        );
        assert(isfinite(output));
        maximumMagnitude = fmaxf(maximumMagnitude, fabsf(output));
        if (sample > 1000) {
            tailEnergy += output * output;
        }
    }

    assert(tailEnergy > 0.0001F);
    assert(maximumMagnitude < 2.0F);
}

void testResetClearsTail() {
    ReverbEffect reverb(SAMPLE_RATE);
    reverb.process(0.8F, true, 0.8F, 0.2F, 1.0F);
    for (int sample = 0; sample < 3000; ++sample) {
        reverb.process(0.0F, true, 0.8F, 0.2F, 1.0F);
    }
    reverb.reset();

    for (int sample = 0; sample < 6000; ++sample) {
        const float output = reverb.process(
            0.0F,
            true,
            0.8F,
            0.2F,
            1.0F
        );
        assert(fabsf(output) < 0.000001F);
    }
}

}  // namespace

int main() {
    testBypassIsDry();
    testImpulseCreatesStableTail();
    testResetClearsTail();
    return 0;
}
