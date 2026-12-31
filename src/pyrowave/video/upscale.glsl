// ProsperoLight - Spatial filter passes for the 4K output.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Appended to yuv.frag's interface. Binding zero is the resolved RGB picture.
#ifdef EASU_FINAL
#define EASU 1
#endif
#define A_GPU 1
#define A_GLSL 1
#if defined(EASU) || defined(RCAS)
#include "ffx-fsr/ffx_a.h"
#ifdef EASU
#define FSR_EASU_F 1
// Explicit gather in GLSL component order. Keep border taps in bounds even on
// software Vulkan drivers where textureGather fails on this fragment shader.
vec4 gatherChannel(vec2 p,int k) {
    ivec2 q=ivec2(floor(p*vec2(1920.,1080.)-.5));
    const ivec2 lo=ivec2(0), hi=ivec2(1919,1079);
    return vec4(texelFetch(yPlane,clamp(q+ivec2(0,1),lo,hi),0)[k],
                texelFetch(yPlane,clamp(q+ivec2(1,1),lo,hi),0)[k],
                texelFetch(yPlane,clamp(q+ivec2(1,0),lo,hi),0)[k],
                texelFetch(yPlane,clamp(q,lo,hi),0)[k]);
}
vec4 FsrEasuRF(vec2 p) { return gatherChannel(p,0); }
vec4 FsrEasuGF(vec2 p) { return gatherChannel(p,1); }
vec4 FsrEasuBF(vec2 p) { return gatherChannel(p,2); }
#else
#define FSR_RCAS_F 1
vec4 FsrRcasLoadF(ivec2 p) { return texelFetch(yPlane,clamp(p,ivec2(0),ivec2(3839,2159)),0); }
void FsrRcasInputF(inout float r,inout float g,inout float b) {}
#endif
#include "ffx-fsr/ffx_fsr1.h"
#elif defined(CAS)
#include "ffx-cas/ffx_a.h"
vec3 CasLoad(ivec2 p) {
    vec3 c=texelFetch(yPlane,clamp(p,ivec2(0),ivec2(1919,1079)),0).rgb;
    return c*c; // Approximate SDR linear light, inverse below.
}
void CasInput(inout float r,inout float g,inout float b) {}
#include "ffx-cas/ffx_cas.h"
#endif
void main() {
    uvec2 p=uvec2(gl_FragCoord.xy);
    uvec4 a,b,c,d;
    vec3 result;
#ifdef EASU
    FsrEasuCon(a,b,c,d,1920.,1080.,1920.,1080.,3840.,2160.);
    FsrEasuF(result,p,a,b,c,d);
#elif defined(RCAS)
    FsrRcasCon(a,2.0*(1.0-conversion.adjust.x));
    FsrRcasF(result.r,result.g,result.b,p,a);
#elif defined(CAS)
    CasSetup(a,b,0.4,1920.,1080.,3840.,2160.);
    CasFilter(result.r,result.g,result.b,p,a,b,false);
    result=sqrt(max(result,vec3(0)));
#elif defined(LUMA)
    // Keep bilinear chroma. Limit luma restoration to the immediate footprint,
    // fading it out on weak compression noise and high-contrast text.
    vec2 uv=gl_FragCoord.xy/conversion.blueExtent.yz;
    vec3 center=texture(yPlane,uv).rgb;
    vec2 dx=vec2(1./1920.,0.);
    vec2 dy=vec2(0.,1./1080.);
    const vec3 y=vec3(.2126,.7152,.0722);
    float l=dot(center,y);
    vec4 n=vec4(dot(texture(yPlane,uv-dx).rgb,y),dot(texture(yPlane,uv+dx).rgb,y),
                dot(texture(yPlane,uv-dy).rgb,y),dot(texture(yPlane,uv+dy).rgb,y));
    float lo=min(min(n.x,n.y),min(n.z,n.w));
    float hi=max(max(n.x,n.y),max(n.z,n.w));
    float span=hi-lo;
    vec2 grad=abs(n.xz-n.yw);
    vec2 weight=(grad+.01)/(grad.x+grad.y+.02);
    float detail=l-.5*dot(weight,n.xz+n.yw);
    // Opposing gradients cancel on alternating thin strokes. Suppress enhancement
    // there and in saturated colours where a channel could clip.
    float coherence=clamp(max(grad.x,grad.y)/max(span,.001),0.,1.);
    float saturation=max(max(center.r,center.g),center.b)-min(min(center.r,center.g),center.b);
    float gain=1.3*conversion.adjust.x*smoothstep(.025,.10,span)*(1.-.7*smoothstep(.45,.85,span));
    gain*=smoothstep(.1,.6,coherence)*(1.-smoothstep(.5,.95,saturation));
    float delta=clamp(gain*detail,max(-.045,min(lo-l,0.)),min(.045,max(hi-l,0.)));
    result=center+delta;
#else
    result=texture(yPlane,gl_FragCoord.xy/conversion.blueExtent.yz).rgb;
#endif
#if defined(RCAS) || defined(LUMA) || defined(EASU_FINAL) || defined(LS1)
    // Optional, single-picture SDR deband. Reject edges, chroma changes and
    // high-frequency texture. Never perturb the motion history or the control.
    if (conversion.adjust.y>0.) {
        vec2 coord=gl_FragCoord.xy/conversion.blueExtent.yz;
        vec2 offset=3.0/conversion.blueExtent.yz;
        vec3 middle=texture(yPlane,coord).rgb;
        vec3 left=texture(yPlane,coord-vec2(offset.x,0)).rgb;
        vec3 right=texture(yPlane,coord+vec2(offset.x,0)).rgb;
        vec3 up=texture(yPlane,coord-vec2(0,offset.y)).rgb;
        vec3 down=texture(yPlane,coord+vec2(0,offset.y)).rgb;
        vec3 spread=max(max(abs(left-middle),abs(right-middle)),
                        max(abs(up-middle),abs(down-middle)));
        float strength=1.-smoothstep(1.1/255.,3./255.,max(spread.r,max(spread.g,spread.b)));
        vec3 diff=.25*(left+right+up+down)-middle;
        result+=strength*clamp(diff,vec3(-.5/255.),vec3(.5/255.));
    }
#endif
#if defined(RCAS) || defined(LUMA) || defined(EASU_FINAL) || defined(LS1)
    // Both halves share the same corrected source picture and output transform.
    if (conversion.adjust.z>0. && gl_FragCoord.x<conversion.blueExtent.y*.5)
        result=textureLod(cbPlane,gl_FragCoord.xy/conversion.blueExtent.yz,0.).rgb;
#endif
    bool outside=false;
    rgb=vec4(clamp(result,0.0,1.0),1.0);
