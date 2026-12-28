"""Run the compositor's actual optional worker against deterministic Vulkan faults."""
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2] / "compositor"


def run(root=ROOT, cc="cc", flags=()):
    hook = (root / "jitter_sr_hook.h").read_text()
    reg = (root / "jsr_register.h").read_text()
    prefix = "#if defined(JSR_POST_PREPARE)"
    guard = hook[hook.index(prefix):hook.index("static void jsr_prepare_poll(void);")]
    guard += "#endif\n#ifdef JSR_PREPARE_ALTERNATE\nACTIVE\n#endif\n"
    for renderer in ("", "DD_ZERO_PRIVATE", "DD_ZERO_REPLAY"):
        for shared in (0, 1):
            for prepare in (0, 1):
                defines = ([f"-D{renderer}"] if renderer else []) + [
                    f"-DJSR_POST_SHARED_LAYOUT={shared}", f"-DJSR_POST_PREPARE={prepare}"]
                result = subprocess.run([cc, "-E", "-P", *defines, "-"], text=True, input=guard,
                                        capture_output=True, check=True)
                expected = "ACTIVE" if renderer and shared and prepare else ""
                if result.stdout.strip() != expected:
                    raise AssertionError(defines)

    # Keep the real graphics state, compute bindings and registration push range.
    helpers = [
        hook[hook.index("static VkResult jsr_compile_compute("):hook.index("static VkPipeline jsr_compute_pipeline(")],
        hook[hook.index("static VkResult jsr_compile_targets("):hook.index("static VkPipeline jsr_targets_pipeline(")],
        reg[reg.index("static int jsr_registration_layout("):reg.index("static int jsr_registration_open(")],
    ]
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp)
        (folder / "prepare_helpers.inc").write_text("\n".join(helpers))
        exe = folder / "prepare"
        subprocess.run([cc, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror", "-pthread",
                        *flags, "-I", root, "-I", folder, Path(__file__).with_suffix(".c"), "-o", exe], check=True)
        subprocess.run([exe], timeout=40, check=True)


if __name__ == "__main__":
    run()
