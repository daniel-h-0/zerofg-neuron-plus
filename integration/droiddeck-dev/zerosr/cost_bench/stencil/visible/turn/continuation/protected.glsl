// For the nearer endpoint the relative pose spans a half-time interval.
// Bound the change in each homogeneous frustum plane at the two ends.
// The midpoint interpolation error is at most |v| * (sum |angles|)^2 / 32,
// since a product of three unit rotations has this second derivative bound.
// The extremum of each linear displacement is at one of four corners.
uvec2 protectedMargin(vec4 p) {
  float w=float(pc.b.x), f=inversesqrt(p.w);
  vec2 halfSize=(vec2(pc.b.xy)-1.0)/(2.0*w);
  vec2 angle=2.0*atan(0.5*abs(p.xy)/f);
  float velocity=angle.x+angle.y+abs(p.z);
  float bend=length(vec3(halfSize,f))*velocity*velocity/32.0+0.002;
  vec2 plane=vec2(0);
  float depth=0.0;
  for(int side=0;side<2;++side){
    mat3 mid=transpose(pose(p,float(side)-0.5));
    for(int corner=0;corner<4;++corner){
      vec2 signXY=vec2((corner&1)==0?-1:1,(corner&2)==0?-1:1);
      vec3 v=vec3(signXY*halfSize,f);
      vec3 d=abs(mid*v-v);
      depth=max(depth,d.z);
      plane=max(plane,f*d.xy+halfSize*d.z);
    }
  }
  if(!(depth+bend<0.80*f))return uvec2(pc.b.xy);
  vec2 delta=(plane+bend*sqrt(vec2(f*f)+halfSize*halfSize))*(w/f);
  // Keep a full pair of cleanup tiles. A 9x9 gather, tile cross,
  // and 8x8 quadrant count must all see valid ordinary color.
  return uvec2(ceil(delta))+uvec2(40);
}
