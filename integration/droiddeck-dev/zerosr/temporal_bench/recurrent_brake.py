"""Use the original Wake overshoot control for native and host qualification."""

import wake_results as control

stage = control.stage_brake


def profile():
    return {
        "executable": control.BRAKE_EXE,
        "source": control.wake.flint.base.r.pins(control.brake_sources()),
        "shaders": {**control.wake.profile()["shaders"], "quad": control.BRAKE_VERTEX},
    }
