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
#ifdef PREDICT
    vec2 stepUV;
#ifdef REGIONAL
    uint supportedCells;
    uint flowMask;
    float flowFraction;
#endif
#endif
#ifdef SPATIAL_REDRAW
    uint expectedFrame;
#endif
} conversion;
#ifdef SPATIAL_REDRAW
// Offline 1:1 SDR redraw. Each prediction word holds Y in the low byte.
// Bind only retired fields. A mismatched owner falls back to decoded Y.
layout(set=0,binding=4,std430) readonly buffer Spatial {
    uint counters[9];
    uint selected;
    uint owner;
} field;
layout(set=0,binding=5) uniform samplerBuffer prediction;
#endif
#ifdef PREDICT
layout(set=1,binding=3) uniform sampler2D history;
#ifdef REGIONAL
layout(set=1,binding=1) uniform sampler2D priorHistory;
layout(set=1,binding=8,std430) readonly buffer Vectors { uint motion[]; };
vec3 cell(ivec2 p) {
    p=clamp(p,ivec2(0),ivec2(59,33));
    int region = ((2*p.y+1)*4/68)*6+p.x/10;
    uint bits = motion[p.y*60+p.x];
    if (bits==0 || (conversion.flowMask & (1u << region))==0) return vec3(0);
    return vec3(unpackSnorm2x16(bits)*(32.0*conversion.flowFraction),1.0);
}

float confidenceAt(vec2 uv, vec2 delta) {
    // Reject stationary detail and disocclusions at each end. The blue
    // channel holds the error of assuming a stationary sample.
    vec4 now = textureLod(history, uv, 0);
    float before = textureLod(priorHistory, uv - 2.0*delta, 0).r;
    float error = abs(now.r - before);
    return (1.0 - smoothstep(0.025, 0.11, error)) *
           (1.0 - smoothstep(0.004, 0.04, error - now.b));
}
vec2 regional(vec2 uv) {
    vec2 pos = uv * vec2(60,34) - 0.5;
    ivec2 p = ivec2(floor(pos));
    vec2 t = fract(pos);
    vec3 step = mix(mix(cell(p), cell(p+ivec2(1,0)), t.x),
                    mix(cell(p+ivec2(0,1)), cell(p+ivec2(1,1)), t.x), t.y);
    vec2 size = vec2(textureSize(history, 0));
    vec2 delta = step.xy / (max(step.z, 0.001) * size);
    vec2 at = uv - delta;
    vec2 edge = min(at, 1.0-at) * size;
    float border = smoothstep(0.0, 1.5, min(edge.x, edge.y));
    float trust = min(confidenceAt(uv,delta), confidenceAt(at,delta));
    return mix(uv, at, trust * border * smoothstep(0.20,0.85,step.z));
}
#endif
float risk(vec2 uv) {
    // Cover both ends of the projected vector so stationary features are
    // neither removed from their old positions nor copied to new positions.
    vec4 m = textureGather(history, uv, 1);
    return max(max(m.x, m.y), max(m.z, m.w));
}
vec2 project(vec2 uv) {
#ifdef REGIONAL
    if (conversion.supportedCells != 0u)
        return regional(uv);
#endif
    vec2 at = uv - conversion.stepUV;
    vec2 edge = min(at, 1.0-at) * vec2(textureSize(history, 0));
    float border = smoothstep(0.0, 1.5, min(edge.x, edge.y));
    float trust = 1.0 - max(risk(uv), risk(at));
    return mix(uv, at, trust * border);
}
#endif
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
#ifdef PREDICT
    uv=project(uv);
#endif
    float y=(texture(yPlane,uv).r-conversion.range.x)*conversion.range.y;
#ifdef SPATIAL_REDRAW
    if(field.selected!=0u && field.owner==conversion.expectedFrame &&
       conversion.expectedFrame!=0u && conversion.blueExtent.w==0.0 &&
       conversion.range.w==1.0 && conversion.blueExtent.yz==vec2(1920,1080) &&
       textureSize(yPlane,0)==ivec2(1920,1080)) {
        uint index=uint(gl_FragCoord.y)*1920u+uint(gl_FragCoord.x);
        y=(texelFetch(prediction,int(index)).r-conversion.range.x)*conversion.range.y;
    }
#endif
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
