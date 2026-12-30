// ProsperoLight - Final display composition before the client's overlay.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
layout(set=0,binding=4,std430) readonly buffer Choice {
    uint flags;
    uint shifts[];
} choice;

// The same descriptor layout as the YUV renderer. These are RGBA8 or FP16 views
// in the order generated, previous, current. Both endpoints exclude the HUD.
float peak(vec3 c) { return max(c.x,max(c.y,c.z)); }
// Compression can vary colour across a fixed edge. Use brightness to
// match the same signed stroke in A and B. A flat background on its
// own cannot veto a moving feature that crosses it at the midpoint.
float luminance(vec3 c) { return dot(c,vec3(0.213,0.715,0.072)); }
vec3 fixedDetail(ivec2 p, ivec2 extent, vec3 a, vec3 b, vec3 x, uint code) {
    float y0=luminance(a);
    float y1=luminance(b);
    float drift=abs(y0-y1);
    if (drift>=24.0/255.0)
        return x;
    const ivec2 side[4]=ivec2[4](ivec2(2,0),ivec2(-2,0),ivec2(0,2),ivec2(0,-2));
    float best=0.0;
    float support=0.0;
    for(int i=0;i<4;i++) {
        ivec2 q=clamp(p+side[i],ivec2(0),extent-1);
        float u=luminance(texelFetch(cbPlane,q,0).rgb);
        float v=luminance(texelFetch(crPlane,q,0).rgb);
        vec2 slope=vec2(y0-u,y1-v);
        float contrast=max(min(slope.x,slope.y),min(-slope.x,-slope.y));
        // Compare the temporal drift on both sides. A local change
        // in brightness on a static stroke keeps the edge strength.
        support+=float(abs(slope.x-slope.y)<10.0/255.0);
        float strength=smoothstep(57.0/255.0,112.0/255.0,contrast);
        best=max(best,strength*(1.0-smoothstep(10.0/255.0,28.0/255.0,abs(u-v))));
    }
    // Repeating textures can resemble fixed graphics after a pan. If
    // both endpoints follow the measured translation, keep the motion.
    // Without a reliable displacement, require agreement over the
    // surrounding stroke. One similar pixel is weak evidence.
    if (code==0u) {
        if (support<3.0 || drift>16.0/255.0)
            return x;
    } else if (best>0.0) {
        ivec2 motion=ivec2(code&31u,code>>5)-16;
        vec3 earlier=texelFetch(cbPlane,clamp(p-motion,ivec2(0),extent-1),0).rgb;
        vec3 later=texelFetch(crPlane,clamp(p+motion,ivec2(0),extent-1),0).rgb;
        vec2 diff=abs(vec2(y1-luminance(earlier),y0-luminance(later)));
        float mismatch=max(diff.x,diff.y)+0.5*min(diff.x,diff.y);
        best*=smoothstep(18.5/255.0,40.5/255.0,mismatch);
    }
    float stable=1.0-smoothstep(10.0/255.0,24.0/255.0,drift);
    float consistent=1.0-smoothstep(32.0/255.0,70.0/255.0,peak(abs(a-b)));
    vec3 center=0.5*(a+b);
    float error=smoothstep(9.5/255.0,21.5/255.0,peak(abs(x-center)));
    return mix(x,center,stable*consistent*best*error);
}

vec3 midpoint(ivec2 p) {
    vec3 b=texelFetch(crPlane,p,0).rgb;
    if ((choice.flags&1u)!=0u)
        return b;
    vec3 x=texelFetch(yPlane,p,0).rgb;
    vec3 a=texelFetch(cbPlane,p,0).rgb;
    // Half-resolution flow can shift a stationary 10-bit gradient at the
    // border. Require a quiet scene and exact local endpoint agreement.
    // A moving edge in either neighbourhood still uses the normal path.
    if ((conversion.blueExtent.w>0.0 || conversion.tone.w>0.0) &&
        (choice.flags&2u)!=0u && all(equal(a,b))) {
        vec2 uv=(vec2(p)+0.5)/vec2(textureSize(crPlane,0));
        if (all(equal(textureGather(cbPlane,uv,0),textureGather(crPlane,uv,0))) &&
            all(equal(textureGather(cbPlane,uv,1),textureGather(crPlane,uv,1))) &&
            all(equal(textureGather(cbPlane,uv,2),textureGather(crPlane,uv,2))))
            return b;
    }
    ivec2 extent=textureSize(crPlane,0);
    uint packed=choice.shifts[(p.y/64)*((extent.x+63)/64)+p.x/64];
    uint code=packed&1023u;
    if (code!=0u) {
        ivec2 motion=ivec2(code&31u,code>>5)-16;
        ivec2 limit=(abs(motion)+1)>>1;
        if (all(greaterThanEqual(p,limit)) && all(lessThan(p,extent-limit))) {
            vec2 center=vec2(p)+0.5;
            vec2 d=0.5*vec2(motion);
            vec3 u=textureLod(cbPlane,(center-d)/vec2(extent),0.0).rgb;
            vec3 v=textureLod(crPlane,(center+d)/vec2(extent),0.0).rgb;
            vec3 aligned=0.5*(u+v);
            float local=1.0-smoothstep(8.5/255.0,32.5/255.0,peak(abs(u-v)));
            float confidence=local*float(packed>>10)/255.0;
            // A moving object can briefly cover a pixel of unchanged
            // background. Test both endpoints in the opposite image,
            // once more at the full displacement. A screen-space mark
            // will usually fail this test in both directions.
            if (peak(abs(a-b))<2.5/255.0 && peak(abs(aligned-a))>=15.5/255.0) {
                vec3 before=texelFetch(cbPlane,clamp(p-motion,ivec2(0),extent-1),0).rgb;
                vec3 after=texelFetch(crPlane,clamp(p+motion,ivec2(0),extent-1),0).rgb;
                vec2 diff=vec2(peak(abs(before-b)),peak(abs(after-a)));
                if (min(diff.x,diff.y)>24.5/255.0)
                    return 0.5*(a+b);
                if (max(diff.x,diff.y)>12.5/255.0 && peak(abs(x-a))<5.5/255.0)
                    confidence=0.0;
            }
            x=mix(x,aligned,confidence);
        }
    }
    float difference=peak(abs(a-b));
    float correction=peak(abs(x-a));
    if (difference<70.0/255.0 && correction>7.5/255.0) {
        x=fixedDetail(p,extent,a,b,x,code);
        correction=peak(abs(x-a));
    }
    // Keep flat static areas free of one-code-value FP16 shimmer.
    if ((choice.flags&2u)!=0u && difference<0.5/255.0 && correction<1.5/255.0)
        return a;
    if (difference>2.5/255.0 || correction<5.5/255.0)
        return x;

    // A common colour alone is ambiguous. A fast thin object can cross
    // an apparently empty patch between A and B. Protect stationary edges
    // only when the surrounding samples also agree at both endpoints.
    const ivec2 delta[4]=ivec2[4](ivec2(1,0),ivec2(-1,0),ivec2(0,1),ivec2(0,-1));
    float change=0.0;
    float edge=0.0;
    vec2 across=vec2(1.0);
    vec2 along=vec2(0.0);
    for(int i=0; i<4; ++i) {
        ivec2 q=clamp(p+delta[i],ivec2(0),textureSize(crPlane,0)-1);
        vec3 u=texelFetch(cbPlane,q,0).rgb;
        vec3 v=texelFetch(crPlane,q,0).rgb;
        change=max(change,peak(abs(u-v)));
        vec2 span=vec2(peak(abs(a-u)),peak(abs(b-v)));
        float contrast=min(span.x,span.y);
        edge=max(edge,contrast);
        across[i/2]=min(across[i/2],contrast);
        along[i/2]=max(along[i/2],max(span.x,span.y));
    }
    // A one-pixel stroke over moving scenery has stable neighbours
    // along the line and persistent contrast on both sides of it.
    bool stroke=(along.x<3.5/255.0 && across.y>24.5/255.0) ||
                (along.y<3.5/255.0 && across.x>24.5/255.0);
    bool stationary=change<4.5/255.0 && edge>15.5/255.0;
    if (stroke || stationary)
        return 0.5*(a+b);

    // A flat interior needs evidence beyond its immediate neighbours.
    // Confirm a wider stationary shape on both axes. A uniform patch
    // alone is never sufficient to suppress a crossing object.
    if (change<4.5/255.0 && correction>13.5/255.0) {
        int consistent=0;
        int edges=0;
        for(int i=0; i<4; ++i) {
            ivec2 q=clamp(p+delta[i]*24,ivec2(0),extent-1);
            vec3 u=texelFetch(cbPlane,q,0).rgb;
            vec3 v=texelFetch(crPlane,q,0).rgb;
            bool fixedColor=peak(abs(u-v))<4.5/255.0;
            consistent+=int(fixedColor);
            edges+=int(fixedColor && min(peak(abs(a-u)),peak(abs(b-v)))>23.5/255.0);
        }
        if (consistent==4 && edges>=1)
            return 0.5*(a+b);
    }
    return x;
}
