// A frame holds every view at the same instant. All deliveries are
// lossless. Reconstruct modulo 256 before converting to ImageData.
async function gameFrame(clip,n){
 const key=clip.rgb[n]
 if(!cache.has(key)){
  const pending=unpackGameFrame(key,clip.width,clip.height)
  cache.set(key,pending)
  pending.catch(()=>{if(cache.get(key)===pending)cache.delete(key)})
  while(cache.size>clip.n)cache.delete(cache.keys().next().value)
 }
 return cache.get(key)
}
async function unpackGameFrame(block,w,h){
 const data=Uint8Array.from(atob(block),c=>c.charCodeAt(0))
 const stream=new Blob([data]).stream().pipeThrough(new DecompressionStream('deflate'))
 const buf=new Uint8Array(await new Response(stream).arrayBuffer())
 const area=w*h,order=library.parents
 if(buf.length!==3*area*(order.length+1))throw Error('Incomplete game frame')
 const planes=[]
 for(let k=0;k<=order.length;k++){
  const base=k?planes[order[k-1]]:null
  const p=new Uint8Array(area*4)
  const at=3*k*area
  for(let i=0;i<area;i++){
   const g=buf[at+area+i], j=4*i
   p[j]=g+buf[at+i]+(base?base[j]:0)
   p[j+1]=g+(base?base[j+1]:0)
   p[j+2]=g+buf[at+area*2+i]+(base?base[j+2]:0)
   p[j+3]=255
  }
  planes.push(p)
 }
 return planes.map(p=>{
  const canvas=document.createElement('canvas')
  canvas.width=w;canvas.height=h
  const data=new ImageData(new Uint8ClampedArray(p.buffer),w,h)
  canvas.getContext('2d').putImageData(data,0,0)
  return canvas
 })
}
async function selectedGameImages(clip,n,streams){
 const views=await gameFrame(clip,n)
 return streams.map(s=>views[s.index])
}
