#version 450
layout(set=0,binding=0) uniform sampler2D yPlane;
layout(set=0,binding=1) uniform sampler2D cbPlane;
layout(set=0,binding=2) uniform sampler2D crPlane;
// Negotiated limited-range YCbCr: Rec.709 SDR (8 or 10 bits) or BT.2020 PQ HDR.
// PQ-coded RGB goes to the HDR10 scanout, through the curve of hdr_tone_mapping.hpp when
// tone mapping is on.
// Coefficients are supplied by the renderer to permit future color matrices.
layout(push_constant) uniform Conversion {
    vec4 redGreen; // R Cr, G Cb, G Cr, chroma neutral
    vec4 blueExtent; // B Cb, width, height, HDR flag
    vec4 range; // luma offset/scale, chroma scale, display area scale
    vec4 adjust; // picture calibration: R, G, B gain, then the bias added before them
    vec4 tone; // HDR tone mapping: knee, inverse, third; 1, 0, 0 changes nothing. Then the dither step
} conversion;
// The NV12 overlay drawn by the common native/RADV overlay code (stream_overlay.hpp),
// with where it goes and how opaque it is.
layout(set=0,binding=3,std430) readonly buffer Overlay {
    uint width; uint height; uint kind; uint alpha; // alpha in thousandths
    uint originX; uint originY; uint scale; uint reserved;
    uint pixels[];
} hud;
layout(location=0) out vec4 rgb;
float overlayByte(uint at) {
    return float((hud.pixels[at/4u]>>((at%4u)*8u))&255u);
}
void main() {
    vec2 uv=gl_FragCoord.xy/conversion.blueExtent.yz;
    uv=(uv-0.5)/conversion.range.w+0.5;
    bool outside=any(lessThan(uv,vec2(0))) || any(greaterThan(uv,vec2(1)));
    float y=(texture(yPlane,uv).r-conversion.range.x)*conversion.range.y;
    float cb=(texture(cbPlane,uv).r-conversion.redGreen.w)*conversion.range.z;
    float cr=(texture(crPlane,uv).r-conversion.redGreen.w)*conversion.range.z;
    vec3 color=vec3(y+conversion.redGreen.x*cr,
                    y+conversion.redGreen.y*cb+conversion.redGreen.z*cr,
                    y+conversion.blueExtent.x*cb);
    rgb=vec4(clamp(conversion.adjust.rgb*(color+conversion.adjust.w),0.0,1.0),1.0);
    vec3 rest=1.0-clamp((rgb.rgb-conversion.tone.x)*conversion.tone.y,0.0,1.0);
    rgb.rgb=min(rgb.rgb,conversion.tone.x)+conversion.tone.z*(1.0-rest*rest*rest);
    // Ten-bit SDR ends in an 8-bit scanout: interleaved gradient noise (Jimenez) of one step
    // keeps the gradients the extra bits carry.
    float noise=fract(52.9829189*fract(dot(floor(gl_FragCoord.xy),vec2(0.06711056,0.00583715))));
    rgb.rgb+=(noise-0.5)*conversion.tone.w;
    if(outside) rgb=vec4(0,0,0,1);
    if(hud.kind!=0u) {
        int scale=int(max(hud.scale,1u));
        ivec2 pos=ivec2(gl_FragCoord.xy)-ivec2(hud.originX,hud.originY);
        if(all(greaterThanEqual(pos,ivec2(0))) && pos.x<int(hud.width)*scale && pos.y<int(hud.height)*scale) {
            uvec2 at=uvec2(pos/scale);
            // Rec.709 limited range, as the native presenter decodes the same surface.
            float l=(overlayByte(at.y*hud.width+at.x)-16.0)/219.0;
            uint block=hud.width*hud.height+(at.y/2u)*hud.width+(at.x/2u)*2u;
            float u=(overlayByte(block)-128.0)/224.0;
            float v=(overlayByte(block+1u)-128.0)/224.0;
            vec3 overlay=clamp(vec3(l+1.5748*v,l-0.187324*u-0.468124*v,l+1.8556*u),0.0,1.0);
            rgb=vec4(mix(rgb.rgb,overlay,float(hud.alpha)/1000.0),1.0);
        }
    }
}
