#version 450
layout(set=0,binding=0) uniform sampler2D source;
layout(push_constant) uniform Trace { uint token; } data;
layout(location=0) out vec4 color;
void main(){
    ivec2 xy=ivec2(gl_FragCoord.xy);
    color=texelFetch(source,xy,0);
    // One diagnostic pixel in the private sink links the image the reader
    // acquired to the exact Post record, even after dropped outputs.
    if(xy==ivec2(0))color=unpackUnorm4x8(data.token|0xff000000u);
}
