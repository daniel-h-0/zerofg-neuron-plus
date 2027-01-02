# Which games the jitter reaches

Measured on 22 and 23 December 2026 on the AYN Thor, with today's accumulator. The question was why so many games were not jittered: ROBOBEAT, for one, had
no shift in any of its draws. The left column is Zero 06, the right one the [wide rules](../SETTINGS.md#which-parts-of-a-frame-are-jittered) of Zero 07. No game has a rule of its own.

The figure is the share of all draws the layer moved in a run of about a minute. It need not be 100 %: shadow maps, effects and text must stay where they are.

| Game | Drawn with | Zero 06 | Wide rules | The compositor's check |
|---|---|---|---|---|
| ROBOBEAT | DXVK, 8-bit scene | 0 % | 53 % | `PASS`, gain 1.14 |
| SULFUR | DXVK, 8-bit scene | 47 % | 99 % | `PASS`, gain 0.90, after the orthographic step |
| KILL KNIGHT | DXVK | 37 % | 88 % | `PASS`, gain 1.15 |
| Ion Fury | OpenGL (zink), straight into the window | not measured | 100 % ([again since January](#multi-draw-in-zink)) | `PASS`, gain 1.31 |
| Queen's Domain | DXVK | 14 % | 17 % | `PASS`, gain 0.86 |
| Ace Combat 7 | DXVK | jittered | 24 % | `PASS`, gain 1.23 |
| Skyrim | DXVK | jittered | jittered | `PASS`, gain 0.85 |
| El Paso, Elsewhere | DXVK | 23 % | 51 % | no verdict on the title screen, whose picture never rests |
| SPRAWL | DXVK | 0 % | 76 % | no verdict on the title screen |
| Thymesia | vkd3d (Direct3D 12) | 0 % | 69 % | `DEAD`: its own TAA takes the shift in |
| Esoteric Ebb, Forgive Me Father, Shadows of Doubt, Zombies Aren't Real | DXVK | 0 % (Shadows of Doubt: not measured) | 41 to 100 % | `DEAD` on a still menu, as it should be: the history stays off there |
| V Rising | DXVK | 6 % | 1 % | only its first settings page seen, which has no scene |
| Crab Champions | DXVK | 0 % | 0 % | `AUTO-SKIP`: its own TAA takes the shift out |
| Deadzone: Rogue | vkd3d (Direct3D 12) | off | off in its scene | its own FSR is running. On the loading screen, where it is not, the layer works |

**All but Skyrim are title screens and menus.** I did not want to load or change anybody's saved game. Play has more draws and more depth than a menu, so it should do
no worse, but that is an expectation. Arx Fatalis ends after three seconds, with the layer and without it.

## What kept the games out

1. **Colour format.** The old rules took 8 bits of colour for a page of text. Many games light their whole scene in 8 bits.
2. **Exact size.** The scene had to be as large as the window. Thymesia draws at 854×480 and scales up.
3. **Direct3D 12 after the first start.** vkd3d then sends only a fingerprint of each shader, and the layer had nothing to change: 30,312 draws in one run. It now asks for
   the shader. Thymesia sent 74, Deadzone 1,128.
4. **Split passes.** On this GPU vkd3d suspends a pass and resumes it, and most of the solid draws are in the second half. They were neither counted nor used to find the scene.
5. **An upscaler that is there but idle.** The jitter used to stay off for good when a game had loaded FSR. Now it is off while the upscaler works.

### Multi-draw in Zink

DD-Turnip 2.0.0 offers `VK_EXT_multi_draw`, and Zink then records its draws through two calls the layer did not know. On 1 January 2027 Ion Fury showed
no draws at all. Since the layer handles both calls, [all of them are moved again](HARDWARE_PARETO_20270101.md#live-games-2-january).

## Is it harmful where a game's own TAA takes the shift in?

In Thymesia the layer moves the scene, but the finished picture does not follow. I took sixteen shots of its title scene in balanced order, with the pattern on and off. With the jitter
the bars of the fence lose most of their stair-steps: the game's TAA uses the four positions as more samples. The finest contrast is 5 to 7 % lower, which on the fence is mostly
those steps. So the layer stays on after `DEAD`. This is one still scene in one game.

## Frame rate

The runs of Zero 06 showed up to 60 pictures a second where these show 40. That is the frame limit set in Steam: KILL KNIGHT ran at 40.0 with the layer off as well, and at 40.2 with it, with the
GPU at 17 and 18 %.
