// Signed differences on the decoded, unscaled game pixels. The visible
// RMS uses the original differences even when the displayed map clips.
function errorMap(actual, truth, mode, gain, energy) {
  const {width: w, height: h, data: rgba} = actual
  const n = w * h
  if (!['luma','fine','color','fine-color'].includes(mode) ||
      ![4,8,16,32].includes(gain) || w !== truth.width || h !== truth.height ||
      !Number.isInteger(w) || !Number.isInteger(h) || w < 1 || h < 1 ||
      energy.length !== n || rgba === truth.data ||
      rgba.length !== 4*n || truth.data.length !== 4*n) {
    throw Error('Invalid reference comparison')
  }
  const color = mode === 'color' || mode === 'fine-color'
  const fine = mode === 'fine' || mode === 'fine-color'
  const u = new Float32Array(n)
  const v = color ? new Float32Array(n) : null
  const ref = truth.data
  for (let i=0, j=0; i<n; i++, j+=4) {
    const r = rgba[j] - ref[j]
    const g = rgba[j+1] - ref[j+1]
    const b = rgba[j+2] - ref[j+2]
    if (color) {
      u[i] = (r-b)*.5
      v[i] = (2*g-r-b)*.25
    } else {
      u[i] = (r+2*g+b)*.25
    }
  }
  for (let y=0, i=0, j=0; y<h; y++) {
    for (let x=0; x<w; x++, i++, j+=4) {
      let a = u[i], b = color ? v[i] : 0
      if (fine) {
        // Replicate the outermost sample, as in tracking_detail.fine.
        const l=x ? i-1 : i, r=x+1<w ? i+1 : i
        const t=y ? i-w : i, d=y+1<h ? i+w : i
        a -= .25*(u[l]+u[r]+u[t]+u[d])
        if (color) b -= .25*(v[l]+v[r]+v[t]+v[d])
      }
      if (color) {
        energy[i] = (a*a+b*b)*.5
        // Convert Co,Cg to signed RGB offsets at fixed luma.
        rgba[j]   = 128 + gain*(a-b)
        rgba[j+1] = 128 + gain*b
        rgba[j+2] = 128 - gain*(a+b)
      } else {
        energy[i] = a*a
        rgba[j] = rgba[j+1] = rgba[j+2] = 128 + gain*a
      }
      rgba[j+3] = 255
    }
  }
}

// Include pixel centres inside the source rectangle. Use the same
// rectangle for both images even when a wipe hides part of each.
function visibleRms(energy, width, sx, sy, sw, sh) {
  const height = energy.length / width
  if (!Number.isInteger(width) || width < 1 || !Number.isInteger(height) ||
      ![sx,sy,sw,sh].every(Number.isFinite)) throw Error('Invalid comparison area')
  const bound = (p, end) => Math.max(0, Math.min(end, Math.ceil(p-.5)))
  const left=bound(sx,width), top=bound(sy,height)
  const right=bound(sx+sw,width), bottom=bound(sy+sh,height)
  if (right<=left || bottom<=top) throw Error('Empty comparison')
  let sum = 0
  for (let y=top; y<bottom; y++) {
    for (let i=y*width+left, end=y*width+right; i<end; i++) sum += energy[i]
  }
  return Math.sqrt(sum/((right-left)*(bottom-top)))
}
