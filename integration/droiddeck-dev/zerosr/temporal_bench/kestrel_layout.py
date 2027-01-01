"""Layout of the private, shared camera and clock observation in Kestrel.

The vote reduction keeps its original 16 by 9 domain. Two invocations
in an extra row estimate motion and check for a large displacement.
Only the motion estimate survives the phase pass. Neither the source ring
nor the format of accumulated image history changes.
"""

import hashlib
import subprocess

import readout

TALLY = "jsr_acc_tally.frag"
SPIRV = TALLY + ".spv"
SAMPLERS = """layout(set = 0, binding = 3) uniform sampler2D u_was;
layout(set = 0, binding = 4) uniform sampler2D u_fine;
layout(set = 0, binding = 5) uniform sampler2D u_present;
layout(set = 0, binding = 6) uniform sampler2D u_past;
"""
EXTRA = """void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    if (at.y == 9) {
        now = ago = all = vec4(0.);
        // Share one camera estimate and one decision across the phase strip.
        if (at.x < 2) {
            int cmd = observe(at.x == 0);
            now = observation;
            ago.x = float(cmd);
        }
        return;
    }
"""
BIND = """    for (int b = 0; b < 2; ++b) {
        ACC_SET(&t->tally[b], &m->vote[0], &m->vote[1], &m->vote[2],
                &m->phase[b], &m->fine, &m->raw[!b], &m->raw[b]);"""


def layout(header, *, slots=11):
    """Accept the pinned Lark layout or the stock integration header."""
    if slots not in (7, 11):
        raise ValueError("unexpected starting phase width")
    # The two source images alternate. Allocate one more descriptor set
    # and select exactly the same bank as the corresponding vote pass.
    for old, new in (
        (f"phase[b], {slots}, 1", "phase[b], 12, 1"),
        ("ACC_OUT(&t->f.tally, 16, 9,", "ACC_OUT(&t->f.tally, 16, 10,"),
        (
            "pyr[2][ACC_LEVELS], solve, tally, coarse",
            "pyr[2][ACC_LEVELS], solve, tally[2], coarse",
        ),
        ("+ 2u * ACC_LEVELS + 2u + 2u * 8u;", "+ 2u * ACC_LEVELS + 3u + 2u * 8u;"),
        (
            """    ACC_SET(&t->tally, &m->vote[0], &m->vote[1], &m->vote[2]);
    for (int b = 0; b < 2; ++b) {""",
            BIND,
        ),
        (
            "            ACC_RUN(ACC_TALLY, t->f.tally, m->tally[0], t->tally);",
            """            pc.cfg[3] = (float)(any != NULL);
            ACC_RUN(ACC_TALLY, t->f.tally, m->tally[0], t->tally[b]);""",
        ),
    ):
        header = readout.once(header, old, new)
    return header


def compose(observer):
    """Keep the vote weights and footprint intact on the first nine rows."""
    src = (readout.SOURCE / TALLY).read_text()
    src = readout.once(
        src,
        "#version 450",
        "#version 450\n#extension GL_EXT_control_flow_attributes : require",
    )
    marker = "layout(location = 0) out vec4 now;"
    src = readout.once(src, marker, SAMPLERS + marker)
    return readout.once(
        src, "void main() {\n", "\nvec4 observation;\n" + observer + "\n" + EXTRA
    )


def phase_coordinates(phase):
    # Even the last, horizontally paired sample belongs to the original
    # domain. Point it at the center of row 8, never into the extra row.
    return readout.once(phase, " / 9. : 8.5 / 9.);", " / 10. : 8.5 / 10.);")


def compile_tally(folder, tools):
    out = folder / SPIRV
    subprocess.run([tools / "glslc", "-O", folder / TALLY, "-o", out], check=True)
    subprocess.run([tools / "spirv-val", "--target-env", "vulkan1.0", out], check=True)
    data = out.read_bytes()
    (folder / "jsr_acc_tally_frag.h").write_text(readout.compiler().header(TALLY, data))
    return hashlib.sha256(data).hexdigest()
