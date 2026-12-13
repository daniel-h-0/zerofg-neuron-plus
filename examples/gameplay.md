# Watch real gameplay

[Overview](../README.md) · [Player](reel.html) · [Renderer](reel.cpp) · [Build script](reel.py) · [Controlled pair](README.md)

Start with **Forza Horizon 5**. Follow the painted arrows as they pass under the car. At ×4 the renderer receives one frame out of four. Watch it fill the other three, then switch the comparison to the original recording and pause on a tree or a road sign.

## Make a player

Use Linux or WSL with a C++17 compiler, Python 3 and FFmpeg with `ffprobe` and `libx264`. The player runs offline in a browser with H.264 support. The first example downloads one public recording from [Sunain Gameplay](https://huggingface.co/datasets/Sunain-Labs/sunain-gameplay/tree/5143e0151144cb4eaba4f58b2bcc594408983292) by Aazar Jan. Run it from the repository root.

```sh
mkdir -p build
curl -fL 'https://huggingface.co/datasets/Sunain-Labs/sunain-gameplay/resolve/5143e0151144cb4eaba4f58b2bcc594408983292/Dataset/Forza%20Horizon%205/Visual/clip_10_1767410019423.mp4' -o build/forza.mp4
python3 examples/reel.py build/drive --clip 4 43 'Forza Horizon 5' build/forza.mp4
```

Open `build/drive/index.html` locally. Keep `clips.js` and the MP4 files beside it. The MP4 stores three views across one video frame so they stay together during seeking and playback. Use the HTML player to choose the views.

* **Held input** repeats the previous real frame until the next one arrives. Look for the difference in motion at 1× playback speed.
* **Original 60 fps** uses the recording at the target time. Pause and step with the arrow keys. On a real input the views should agree apart from compression. On a phase such as 1/4, the original is a frame the renderer never saw.
* **Wipe** puts both views at the same coordinates. Drag the divider across a moving edge or use the bracket keys. **Output only** shows the complete sequence.

## Five excerpts

Each title links to its exact source video. Save the files under their original names in `build/clips/` for the command below. The table gives mean absolute RGB error on a 0–255 scale over intervening frames only, measured before H.264 compression. A lower score means closer agreement with the recording.

| Recording | First frame | Factor | Hold | Mode 43 | Where to look |
| --- | ---: | ---: | ---: | ---: | --- |
| [Forza Horizon 5](https://huggingface.co/datasets/Sunain-Labs/sunain-gameplay/resolve/5143e0151144cb4eaba4f58b2bcc594408983292/Dataset/Forza%20Horizon%205/Visual/clip_10_1767410019423.mp4) | 43 | ×4 | 9.877 | 6.365 | The roof against the trees and the arrows on the road. |
| [Fortnite](https://huggingface.co/datasets/Sunain-Labs/sunain-gameplay/resolve/5143e0151144cb4eaba4f58b2bcc594408983292/Dataset/Fortnite/Visual/clip_9_1767314874816.mp4) | 73 | ×2 | 10.013 | 7.365 | The transition to a fixed sight with a moving fence behind it. |
| [Ghost Recon Breakpoint](https://huggingface.co/datasets/Sunain-Labs/sunain-gameplay/resolve/5143e0151144cb4eaba4f58b2bcc594408983292/Dataset/Ghost%20Recon%20Breakpoint/Action/clip_10_1767496181610.mp4) | 1953 | ×3 | 13.074 | 5.820 | The backpack silhouette against snow and tree trunks. |
| [Asphalt Legends](https://huggingface.co/datasets/Sunain-Labs/sunain-gameplay/resolve/5143e0151144cb4eaba4f58b2bcc594408983292/Dataset/Asphalt%20Legends/Visual/clip_9_1767817128527.mp4) | 163 | ×4 | 13.404 | 7.975 | The speed digits, car edges and passing traffic. |
| [Destiny 2](https://huggingface.co/datasets/Sunain-Labs/sunain-gameplay/resolve/5143e0151144cb4eaba4f58b2bcc594408983292/Dataset/Destiny%202/Action/clip_10_1767753151264.mp4) | 598 | ×4 | 15.464 | 8.828 | The orange dome crossing the foreground during a fast camera move. |

```sh
python3 examples/reel.py build/gallery \
  --clip 4 43 'Forza Horizon 5' build/clips/clip_10_1767410019423.mp4 \
  --clip 2 73 'Fortnite' build/clips/clip_9_1767314874816.mp4 \
  --clip 3 1953 'Ghost Recon Breakpoint' build/clips/clip_10_1767496181610.mp4 \
  --clip 4 163 'Asphalt Legends' build/clips/clip_9_1767817128527.mp4 \
  --clip 4 598 'Destiny 2' build/clips/clip_10_1767753151264.mp4
```

Each `--clip` takes the factor, zero-based first frame, display title and video file. Substitute any evenly timed 60 fps recording. Choose a fresh output directory. `--mode` defaults to 43 and `--seconds` defaults to 4. Each four-second span includes 241 frames with the closing endpoint. Across these five excerpts the player compares 820 intermediate frames.

## Reading the results

The [desktop renderer](../bench/resident/adaptive/pipeline.h) gets only the two endpoints of each interval. At ×2, ×3 and ×4 this corresponds to 30, 20 and 15 real inputs per second. A correct timestamp can still contain a repeated picture. The player preserves repeats, including the ones that favor holding an endpoint.

The script fits each recording into 1280×720 and pads the sides when needed. The score includes that padding. Compare within a row. The clips differ in motion, factor and source geometry. These demonstrations use the scalar implementation. The [device studies](../RESULTS.md) cover GPU contention, delivery and separate image-quality tests.

`clip-N.csv` has one row per intermediate image. `index` counts from zero within the excerpt. Divide `hold` or `output` by `1280 × 720 × 3` for that frame’s mean absolute error. `cut` and `separated` record the renderer’s decisions for its source pair.

Run `bash examples/check-reel.sh` for an offline check. It changes every withheld frame while keeping the endpoints fixed and verifies the renderer produces identical pixels. Keep the source videos, scores and playable output in an ignored directory.
