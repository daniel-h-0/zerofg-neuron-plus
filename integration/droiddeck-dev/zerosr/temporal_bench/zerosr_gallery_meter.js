// Inline in the original-frame gallery. Work on decoded RGB at the output
// resolution, before CSS zoom, outlines or the scored-tile mask.
const patchMeter = (() => {
    'use strict'
    const W = 1920, H = 1080, MIN = 8
    const limit = (x, low, high) => Math.max(low, Math.min(high, x))

    function parse(value) {
        if (!/^\d{1,4}(,\d{1,4}){3}$/.test(value)) return null
        const [x, y, r, b] = value.split(',').map(Number)
        if (r > W || b > H || r - x < MIN || b - y < MIN) return null
        return [x, y, r, b]
    }

    // Equivalent to surface_tiles.columns up to rotation of the sine and
    // cosine subspace. At 2x there is only one nonconstant column.
    function columns(n, rate) {
        const basis = []
        for (const fn of [() => 1, Math.cos, Math.sin]) {
            const v = Float64Array.from({length: n}, (_, i) => fn(2 * Math.PI * rate * i))
            for (const b of basis) {
                let dot = 0
                for (let i = 0; i < n; i++) dot += b[i] * v[i]
                for (let i = 0; i < n; i++) v[i] -= b[i] * dot
            }
            const norm = Math.sqrt(v.reduce((sum, a) => sum + a * a, 0))
            if (norm > 1e-6) basis.push(v.map(a => a / norm))
        }
        return basis
    }

    function analyze(rgba, w, h, sourceWidth, sourceHeight) {
        if (!Number.isInteger(w) || !Number.isInteger(h) || w < MIN || h < MIN ||
            w > W || h > H || rgba.length !== 4 * w * h ||
            !Number.isInteger(sourceWidth) || !Number.isInteger(sourceHeight) ||
            sourceWidth < W / 2 || sourceWidth > W || sourceHeight < H / 2 || sourceHeight > H)
            throw RangeError('Invalid patch dimensions')
        // For the two short periods use whole cycles and retain the mean,
        // matching inspection() on the reported 1.5x crops. At fractional
        // periods remove DC as in grid() and use the whole interior.
        const period = sourceWidth === 1280 && sourceHeight === 720 ? 3 :
            sourceWidth === 960 && sourceHeight === 540 ? 2 : 0
        const width = w - 2, height = h - 2
        const u = period ? width - width % period : width
        const v = period ? height - height % period : height
        const p = columns(u, sourceWidth / W), q = columns(v, sourceHeight / H)
        const coeff = new Float64Array(p.length * q.length)
        const row = new Float64Array(p.length)
        // Store four times brightness, so a frame awaiting a neighbour
        // takes two bytes per pixel and retains quarter-code changes.
        const y = new Uint16Array(w * h)
        for (let i = 0, j = 0; i < y.length; i++, j += 4)
            y[i] = rgba[j] + 2 * rgba[j + 1] + rgba[j + 2]

        let fine = 0
        for (let j = 0; j < height; j++) {
            row.fill(0)
            for (let i = 0, k = (j + 1) * w + 1; i < width; i++, k++) {
                const a = y[k] - .25 * (y[k - 1] + y[k + 1] + y[k - w] + y[k + w])
                fine += a * a
                if (i < u) for (let s = 0; s < p.length; s++) row[s] += a * p[s][i]
            }
            if (j < v) for (let t = 0, k = 0; t < q.length; t++)
                for (let s = 0; s < p.length; s++) coeff[k++] += q[t][j] * row[s]
        }
        if (!period) coeff[0] = 0
        return {
            grid: .25 * Math.sqrt(coeff.reduce((sum, a) => sum + a * a, 0) / (u * v)),
            fine: .25 * Math.sqrt(fine / (width * height)),
            y
        }
    }

    function measure(...args) {
        const {grid, fine} = analyze(...args)
        return {grid, fine}
    }

    // One immutable burst per panel and selection. Visits can start in
    // the middle, arrive out of order, or repeat while panning. Count each
    // of the seven chronological differences once, never the loop seam.
    function sequence() {
        let key, frames, count, changes, summary
        function reset(id) {
            key = id
            frames = new Array(8)
            count = changes = 0
            summary = null
        }
        function visit(id, index, read) {
            if (!Number.isInteger(index) || index < 0 || index >= 8)
                throw RangeError('Invalid burst frame')
            if (!frames || key !== id) reset(id)
            if (!frames[index]) {
                const frame = analyze(...read())
                frames[index] = frame
                count++
                for (const j of [index - 1, index + 1]) {
                    const other = frames[j]
                    if (!other) continue
                    for (let k = 0; k < frame.y.length; k++) {
                        const diff = frame.y[k] - other.y[k]
                        changes += diff * diff
                    }
                }
                const pixels = frame.y.length
                // Retain pixels only on the boundary of a run.
                for (const j of [index - 1, index, index + 1]) {
                    if (frames[j] && (j === 0 || frames[j - 1]) && (j === 7 || frames[j + 1]))
                        frames[j].y = null
                }
                if (count === 8) {
                    const rms = field => Math.sqrt(frames.reduce((a, f) => a + f[field] ** 2, 0) / 8)
                    summary = {grid: rms('grid'), fine: rms('fine'), change: .25 * Math.sqrt(changes / (7 * pixels))}
                }
            }
            const {grid, fine} = frames[index]
            return {grid, fine, count, summary}
        }
        return {visit, reset}
    }

    function mount({button, bar, caption, clear, pair, sides, pause, view, reference}) {
        const surface = document.createElement('canvas')
        const ctx = surface.getContext('2d', {willReadFrequently: true})
        const slots = sides.map(side => {
            const border = document.createElement('div')
            border.hidden = true
            border.className = 'meter-outline'
            side.append(border)
            const text = document.createElement('div')
            text.className = 'local meter-result'
            text.hidden = true
            const burst = document.createElement('div')
            burst.className = 'local burst-result'
            burst.hidden = true
            side.after(text, burst)
            return {border, text, burst, track: sequence()}
        })
        let box = null, drag = null, pictures = null, size = null, active = false, frame, source
        function drawMode(on) {
            drag = null
            active = on
            pair.classList.toggle('drawing-area', on)
            button.setAttribute('aria-pressed', String(on))
            button.textContent = on ? 'Finish drawing' : box ? 'Redraw area' : 'Measure area'
            bar.hidden = !box
            bar.querySelector('span').textContent = on
                ? 'Drag on either picture or tap to place. Arrow keys move the box. Esc finishes.'
                : 'Play once for all 8 frames. Real texture and motion also count.'
        }
        function hideReadings() {
            pictures = null
            for (const {text, burst, track} of slots) {
                text.hidden = burst.hidden = true
                track.reset()
            }
        }
        function position() {
            const {x: cx, y: cy, zoom: z} = view()
            for (const {border, text, burst} of slots) {
                border.hidden = !box
                if (!box) {
                    text.hidden = burst.hidden = true
                    continue
                }
                const [x, y, r, b] = box
                border.style.left = (50 + 100 * z * (x / W - cx)) + '%'
                border.style.top = (50 + 100 * z * (y / H - cy)) + '%'
                border.style.width = (100 * z * (r - x) / W) + '%'
                border.style.height = (100 * z * (b - y) / H) + '%'
            }
            if (box) {
                const [x, y, r, b] = box
                caption.textContent = (r - x) + ' × ' + (b - y) + ' at ' + x + ', ' + y
            }
        }
        function update() {
            position()
            if (!box || !pictures || drag) return
            const [x, y, r, b] = box, w = r - x, h = b - y
            if (surface.width !== w || surface.height !== h) {
                surface.width = w
                surface.height = h
            }
            const [sw, sh] = size.split('x').map(Number)
            const key = [source, size, ...box].join('|')
            slots.forEach(({text, burst, track}, i) => {
                text.style.visibility = burst.style.visibility = ''
                text.hidden = false
                try {
                    const {grid, fine, count, summary} = track.visit(key, frame, () => {
                        ctx.drawImage(pictures[i], x, y, w, h, 0, 0, w, h)
                        return [ctx.getImageData(0, 0, w, h).data, w, h, sw, sh]
                    })
                    text.innerHTML = '<b>Area now</b><span>Grid <strong>' + grid.toFixed(3) +
                        '</strong></span><span>Fine variation <strong>' + fine.toFixed(3) + '</strong></span>'
                    burst.hidden = false
                    if (!summary) burst.textContent = 'Measured ' + count + ' of 8 frames'
                    else burst.innerHTML = '<b>8 frames</b><span>Grid <strong>' + summary.grid.toFixed(3) +
                        '</strong></span><span>Fine variation <strong>' + summary.fine.toFixed(3) +
                        '</strong></span><span>Area change <strong>' + summary.change.toFixed(3) + '</strong></span>'
                } catch {
                    text.textContent = 'Pixel readings unavailable in this browser.'
                    burst.hidden = true
                    track.reset()
                }
            })
        }
        function restore(value) {
            box = value
            hideReadings()
            drawMode(false)
            position()
        }
        function rect(x, y, w, h) {
            x = limit(Math.round(x), 0, W - w)
            y = limit(Math.round(y), 0, H - h)
            return [x, y, x + w, y + h]
        }
        function centered(x, y) {
            return rect(x - 24, y - 18, 48, 36)
        }
        button.onclick = () => {
            pause()
            if (!box) {
                const {x, y, zoom} = view()
                const ref = reference()
                box = ref && Math.abs((ref[0] + ref[2]) / (2 * W) - x) < .5 / zoom &&
                    Math.abs((ref[1] + ref[3]) / (2 * H) - y) < .5 / zoom
                    ? ref.slice() : centered(x * W, y * H)
            }
            drawMode(!active)
            update()
        }
        clear.onclick = () => {
            box = null
            for (const {track} of slots) track.reset()
            drawMode(false)
            position()
            button.focus({preventScroll: true})
        }
        function point(side, event) {
            const {x, y, zoom} = view(), r = side.getBoundingClientRect()
            return [limit(Math.round(W * (x + ((event.clientX - r.left) / r.width - .5) / zoom)), 0, W),
                    limit(Math.round(H * (y + ((event.clientY - r.top) / r.height - .5) / zoom)), 0, H)]
        }
        function move(side, event) {
            const [x, y] = point(side, event)
            const {sx, sy} = drag
            const w = Math.abs(sx - x), h = Math.abs(sy - y)
            box = w < 3 && h < 3 ? centered(x, y) :
                rect(Math.min(sx, x), Math.min(sy, y), Math.max(w, MIN), Math.max(h, MIN))
            position()
        }
        for (const side of sides) {
            const capture = (type, fn) => side.addEventListener(type, event => {
                if (!active) return
                event.stopImmediatePropagation()
                fn(event)
            }, true)
            capture('pointerdown', event => {
                if (event.button !== 0 || drag) return
                pause()
                const [sx, sy] = point(side, event)
                side.setPointerCapture(event.pointerId)
                drag = {sx, sy, old: box, id: event.pointerId}
                // Keep the measured rows in the layout. Collapsing a
                // wrapped row can scroll the panel under the pointer.
                for (const {text, burst} of slots)
                    text.style.visibility = burst.style.visibility = 'hidden'
            })
            capture('pointermove', event => {
                if (event.pointerId === drag?.id) move(side, event)
            })
            capture('pointerup', event => {
                if (event.pointerId !== drag?.id) return
                move(side, event)
                drawMode(false)
                update()
            })
            capture('lostpointercapture', event => {
                if (event.pointerId !== drag?.id) return
                box = drag.old
                drag = null
                update()
            })
        }
        document.addEventListener('keydown', event => {
            if (!active || event.altKey || event.ctrlKey || event.metaKey ||
                /^(INPUT|SELECT|TEXTAREA)$/.test(event.target.tagName)) return
            const dx = Number(event.key === 'ArrowRight') - Number(event.key === 'ArrowLeft')
            const dy = Number(event.key === 'ArrowDown') - Number(event.key === 'ArrowUp')
            if (!dx && !dy && event.key !== 'Escape') return
            event.stopImmediatePropagation()
            event.preventDefault()
            if (event.key === 'Escape') drawMode(false)
            else {
                const [x, y, r, b] = box, step = event.shiftKey ? 8 : 1
                box = rect(x + step * dx, y + step * dy, r - x, b - y)
            }
            update()
        }, true)
        return {
            position, restore, hideReadings,
            value: () => box?.join(','),
            display(images, input, index, pairId) {
                pictures = images
                size = input
                frame = index
                source = pairId
                update()
            }
        }
    }
    return {parse, measure, sequence, mount}
})()
