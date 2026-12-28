"""Offline probes using only existing GPU reduction words. These do not alter the renderer."""
from telemetry import require


def choices(q):
    # Compare only additional edits. Never reverse the existing renderer.
    previous = q['prior']
    require((previous is None) == bool(q['fresh']), 'missing correlation history')
    abrupt = previous is None or previous - q['corr'] >= .20
    total = q['mad']
    mixed = total >= 16 and 2*q['mean_delta'] <= total
    common = bool(not q['cut'] and abrupt and mixed)
    # The periphery's shared dark samples do not vote on round trips.
    # Test at the two existing confidence bounds, widening 10% tolerated
    # rim support to the minimum 1/3 currently used for a credible pan.
    count = max(1/q['points'], 1 - q['dark'])
    rim = common and q['matches'] * 10 <= count
    weak = common and q['matches'] * 3 < count
    # Distinguish edits with a visible distribution change from photographs
    # at similar exposure. Reject strong camera agreement on fresh starts.
    changed = bool(weak and q['shift'] >= 8 and q['cost'] is not None
                   and q['cost'] >= .625 * q['contrast'])
    warm = weak and previous is not None
    # Challenge abrupt motion from a hold. Reuse the 10% reciprocal
    # and eight-level distribution bounds from the original detector.
    cautious = warm and (rim or q['shift'] >= 8)
    return dict(weak=weak, rim=rim, changed=changed, warm=warm, cautious=cautious)
