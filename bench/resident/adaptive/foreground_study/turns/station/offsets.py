"""Additional isolated Station cut pairs with both directions of timing uncertainty."""
import json
import sys

import station


SHA256 = "e96693b078dbc00a6c60eb2d287024c90b84eb519dd4a8068f53964af181a980"


def layout():
    known = {(r["left"], r["right"]) for r in station.layout() if r["camera"] == "cut"}
    rows = []
    for gap in (2, 3, 4):
        for dt in (1, 2, 4):
            for start in range(station.FRAMES - dt * gap):
                stop = start + dt * gap
                if (start, stop) not in known:
                    rows.append(dict(id=len(rows), start=start, stop=stop, gap=gap, dt=dt,
                                     targets=list(range(start + dt, stop, dt))))
    return rows


def encoded():
    result = (json.dumps(layout(), sort_keys=True, separators=(",", ":")) + "\n").encode()
    if station.sha(result) != SHA256:
        raise ValueError("Unexpected Station cut offset schedule")
    return result


if __name__ == "__main__":
    sys.stdout.buffer.write(encoded())
