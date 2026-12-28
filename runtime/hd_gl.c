/* The remastered picture with the graphics chip (OpenGL ES 3): everything here runs on the drawing thread, called by hires.c.
 *
 * A frame: the shadow map; the solid polygons with their normals and depths; contact shading from those; the see-through polygons;
 * outlines and fog; then, for each screen at its own resolution, the DS's 2D layers with the 3D picture among them. */
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include "hd_int.h"
#include "learnt.h"
#include "hd_gles.h"

static EGLDisplay dpy;
static EGLContext ctx;
static EGLSurface idle;

/* ---- shaders ---- */
#define VERSION "#version 300 es\n"
#define HEAD VERSION PREC
#define PREC "precision highp float;precision highp int;precision highp usampler2D;precision highp sampler2D;precision highp sampler2DShadow;\n"
static const char vs_full[] = HEAD "out vec2 q;void main(){vec2 p=vec2(float(gl_VertexID&1)*4.-1.,float(gl_VertexID>>1)*4.-1.);q=p*.5+.5;gl_Position=vec4(p,0.,1.);}";

/* f: for the sun a world wrapped round a cylinder is laid out flat, or its shadows would swing as things roll towards the viewer */
static const char vs_scene[] = PREC
"layout(location=0)in vec3 p;layout(location=1)in vec3 n;layout(location=2)in vec2 uv;layout(location=3)in vec4 c;layout(location=4)in vec3 f0;layout(location=5)in vec4 lm;\n"
"uniform mat4 P;uniform vec4 vp;uniform mat4 L;uniform float bias;uniform vec3 pull;uniform vec2 room;uniform vec3 roll;uniform float ground,own;uniform vec3 sunv;uniform vec4 tsize;\n"
"out vec3 vn;out vec3 fn;out vec2 t;out vec4 col;out float w;out float wd;out vec3 sp;flat out vec4 lim;\n"
/* half a texel of the game's is kept from what must not be mixed in */
"void main(){vec4 k=P*vec4(p,1.),z=tsize;lim=vec4(lm.x>254.?-1e6:(lm.x*8.+.5)*z.x,lm.z>254.?-1e6:(lm.z*8.+.5)*z.y,lm.y>254.?1e6:(lm.y*8.-.5)*z.x,lm.w>254.?1e6:(lm.w*8.-.5)*z.y);\n"
/* what lies just on the last plane, as the pictures of a film do, is there on a DS (.999999) */
/* a layer lying on another: as if that much nearer, by the distance the DS allows; the ground: a little further off than what lies on it */
"if(pull.x!=0.)k.z=(pull.z/max(k.w-pull.x,k.w*.5)-pull.y)*k.w;k.z+=room.x*k.w;gl_Position=vec4(k.xy*vp.xy+vp.zw*k.w,k.z*.999999,k.w);vn=n;t=uv;col=c;w=k.w;wd=k.w-pull.x+room.y;vec3 f=f0,fm=n;if(roll.z>0.){vec2 u=normalize(p.yz-roll.xy);fm=vec3(n.x,dot(n.yz,u),dot(n.yz,vec2(-u.y,u.x)));}if(ground>0.){fm=vec3(0.,1.,0.);if(abs(f.y)<.3)f.y=0.;}fn=fm;sp=(L*vec4(f+fm*bias+sunv*own,1.)).xyz*.5+.5;}";
static const char fs_scene[] = PREC
"in vec3 vn;in vec3 fn;in vec2 t;in vec4 col;in float w;in float wd;in vec3 sp;flat in vec4 lim;\n"
"layout(location=0)out vec4 o;layout(location=1)out vec4 a1;\n"
"uniform sampler2D tex;uniform sampler2DShadow sh;uniform vec3 toon[32];uniform float noise;\n"
"uniform int mode,hastex,high,cutout,part,lit;uniform float alpha,ref,id,shade,smap;uniform vec3 sun;uniform float ground;\n"
/* the contact shading and the light edge (fs_shade) at once, where they are known from a small picture of the same shapes: ao, d0. One over the distance between
 * four of its places is right on any plane. con: one over the picture's size, and whether it is so. The outlines (fs_edge) as well, where px is not nothing: g0 */
"uniform sampler2D ao,d0,g0;uniform vec4 un;uniform vec3 rim,con;uniform vec2 px;uniform vec3 ecol[8];uniform vec3 pull;\n"
"float near(float z){return z>=un.y?1./6e4:un.x==0.?1./max(z*4096.*un.w,1e-6):(z*2.-1.+un.z)/(un.x*un.w);}\n"
"\n#if __VERSION__>=310\n"             /* four at once: 3 reads for each pixel and not 12 */
"vec4 near(vec4 z){return un.x==0.?mix(1./max(z*4096.*un.w,1e-6),vec4(1./6e4),greaterThanEqual(z,vec4(un.y))):mix((z*2.-1.+un.z)/(un.x*un.w),vec4(1./6e4),greaterThanEqual(z,vec4(un.y)));}\n"
"float near(vec2 u){vec2 f=u*vec2(textureSize(d0,0))-.5;f-=floor(f);vec4 z=near(textureGather(d0,u));vec2 x=mix(z.wx,z.zy,f.x);return mix(x.x,x.y,f.y);}\n"
"#else\n"
"float near(vec2 u){ivec2 m=textureSize(d0,0)-1;vec2 g=u*vec2(m+1)-.5,b=floor(g),f=g-b;ivec2 a=clamp(ivec2(b),ivec2(0),m),c=min(a+1,m);\n"
" return mix(mix(near(texelFetch(d0,a,0).r),near(texelFetch(d0,ivec2(c.x,a.y),0).r),f.x),mix(near(texelFetch(d0,ivec2(a.x,c.y),0).r),near(texelFetch(d0,c,0).r),f.x),f.y);}\n"
"#endif\n"
/* nine reads that weigh 5 x 5 places of the map like a tent: no steps, wherever its grid lies */
"float soft(vec3 p){vec2 u=p.xy/smap,b=floor(u+.5),f=u+.5-b;vec2 a0=4.-3.*f,a1=vec2(7.),a2=1.+3.*f;b-=.5;\n"
" vec3 ux=vec3((3.-2.*f.x)/a0.x-2.,(3.+f.x)/7.,f.x/a2.x+2.),uy=vec3((3.-2.*f.y)/a0.y-2.,(3.+f.y)/7.,f.y/a2.y+2.),wx=vec3(a0.x,a1.x,a2.x),wy=vec3(a0.y,a1.y,a2.y);float s=0.;\n"
" for(int y=0;y<3;y++)for(int x=0;x<3;x++)s+=wx[x]*wy[y]*texture(sh,vec3((b+vec2(ux[x],uy[y])+.5-.5)*smap,p.z));return s/144.;}\n"
"void main(){\n"
"\n#if defined(SAMPLES)&&!defined(SOLID)\n"
" gl_SampleMask[0]=15;\n"
"#endif\n"
" vec4 x=vec4(1.);vec3 v=col.rgb;float a=alpha;\n"
" if(mode==2)v=toon[int(col.r*31.+.5)];\n"
" vec3 r=v;\n"
" if(hastex==1){x=texture(tex,clamp(t,lim.xy,lim.zw));\n"
"\n#ifndef SOLID\n"
"  if(cutout==1){\n"
"#ifdef SAMPLES\n"
/* the edge of a cut-out picture runs through the pixel: it covers that share of its samples */
"   float g=clamp((x.a-.5)/max(fwidth(x.a),.02)+.5,0.,1.);int m=int(g*4.+.5);if(m==0)discard;gl_SampleMask[0]=m==4?15:m==3?7:m==2?5:1;x.a=1.;\n"
"#else\n"
"   x.a=x.a<.5?0.:1.;\n"
"#endif\n"
"  }\n"
"#endif\n"
"  if(mode==1)r=mix(v,x.rgb,x.a);else{r=v*x.rgb;a*=x.a;if(mode==2&&high==1)r=min(r+v,1.);}}\n"
"\n#ifndef SOLID\n"
" if(a<=ref)discard;\n"
" if(part==1&&a<.985)discard;if(part==2&&a>=.985)discard;\n"
"#endif\n"
" vec3 N=normalize(vn);\n"
" if(lit==1&&shade>0.){float d=dot(normalize(fn),sun),s=1.;\n"
"  float to=smoothstep(-.1,.3,d);if(to>0.&&all(greaterThan(sp,vec3(0.)))&&all(lessThan(sp,vec3(1.)))){s=soft(sp);vec2 e=min(sp.xy,1.-sp.xy);s=mix(1.,s,smoothstep(0.,.05,min(e.x,e.y)));}\n"
"  s=min(s,to);r*=1.+shade*(.22*s-(1.-s));}\n"
"\n#ifdef DEPTHW\n"
" float z0=wd/4096.;\n"
"#else\n"
" float z0=gl_FragCoord.z;\n"
"#endif\n"
/* a layer that is pulled to the front to be seen lies as far off as what it is on */
"  vec2 q=gl_FragCoord.xy*con.xy;int k=int(id+.5);bool on=pull.x>0.&&(con.z>0.||px.x>0.);if(on)z0=texture(d0,q).r;\n"
" if(con.z>0.&&lit==1){float f=texture(ao,q).r;\n"
"  if(rim.z>0.&&z0<un.y){float w0=1./(on?near(q):near(z0)),e=1.+w0*near(q+rim.xy)-2.*w0*near(q+rim.xy*.5);f*=1.+rim.z*(step(.0476,e)+step(e,-.0476)*.5);}r=min(r,1.)*f;}\n"
" if(px.x>0.&&(k&64)!=0){ivec2 m=textureSize(d0,0)-1;bool e=false;for(int i=0;i<4;i++){\n"
"  ivec2 p=clamp(ivec2((q+px*vec2(float(i==0)-float(i==1),float(i==2)-float(i==3)))*vec2(m+1)),ivec2(0),m);\n"
"  e=e||(z0<texelFetch(d0,p,0).r&&(int(texelFetch(g0,p,0).z*255.+.5)&63)!=(k&63));}if(e)r=ecol[(k&63)>>3];}\n"
" if(part==3)a*=smoothstep(0.,1.,col.a)/smoothstep(0.,1.,.502)*.5;o=vec4(r*a,a);a1=vec4(N.xy*.5+.5,id/255.,(4.+ground+(N.z<0.?2.:0.)+(lit==1?0.:8.))/255.);\n"
"#ifdef DEPTHW\n"
" gl_FragDepth=(wd+noise*(fract(sin(dot(floor(gl_FragCoord.xy),vec2(12.9898,78.233)))*43758.5453)-.5))/4096.;\n"
"#endif\n"
"}";
static const char vs_sun[] = HEAD "layout(location=4)in vec3 f;layout(location=2)in vec2 uv;uniform mat4 L;out vec2 t;void main(){t=uv;gl_Position=L*vec4(f,1.);gl_Position.z=max(gl_Position.z,-1.);}";       /* what stands before the map's first plane still casts */
/* one that comes in: more and more of the map's places, evenly spread, which its soft edges blend */
static const char fs_come[] = HEAD "in vec2 t;uniform sampler2D tex;uniform float much;void main(){ivec2 p=ivec2(gl_FragCoord.xy)&3;int a=p.x^p.y,k=(a&1)*8+(p.y&1)*4+(a>>1)*2+(p.y>>1);if(texture(tex,t).a<.5||(float(k)+.5)/16.>much)discard;}";
static const char fs_sun[] = HEAD "in vec2 t;uniform sampler2D tex;void main(){if(texture(tex,t).a<.5)discard;}";
static const char fs_none[] = HEAD "void main(){}";

/* What lies at a place of the picture beside its colour, a byte each: the normal across and up; the polygon's number, with 64 for an outline and 128
 * for fog; and 1 ground, 2 turned away, 4 anything at all, 8 not lit. Its distance comes from the depth buffer: un, asp and wide say how. */
#define FAR "uniform sampler2D g,d0;uniform vec4 un;uniform vec2 asp;uniform float wide;\n" \
"float far(vec2 u){float z=texture(d0,u).r;return z>=un.w?-1.:(un.z==0.?z*4096.:un.z/(z*2.-1.+asp.y))*wide;}\n" \
"float off(vec2 u){float z=far(u);return z<=0.?6e4:z;}\n"
/* contact shading: how much of the space above a point is filled, from the depths around it */
static const char fs_ao[] = HEAD
"in vec2 q;out vec4 o;\n" FAR
/* rows of ground do not quite meet, and the step is not to be seen: ground is shaded only by what stands higher than such a step.
 */
/* the middle of the place that is read: beside it a slope would be thought higher or lower than it is, in bands */
"vec2 mid(vec2 u){vec2 s=vec2(textureSize(d0,0));return(floor(u*s)+.5)/s;}\n"
"vec3 at(vec2 u,float w){return vec3((u*2.-1.)*un.xy*w,-w);}\n"
"void main(){vec4 c=texture(g,q);int k0=int(c.w*255.+.5);float w=far(q);if((k0&12)!=4||w<=0.){o=vec4(1.);return;}\n"
" vec2 q0=mid(q);vec2 m0=c.xy*2.-1.;vec3 N=vec3(m0,sqrt(max(0.,1.-dot(m0,m0))));bool gr=(k0&1)!=0;if((k0&2)!=0)N.z=-N.z;\n"
" vec3 p=at(q0,w);float R=.045,wr=R*2.*un.y*w,s=0.;\n"
" ivec2 m=ivec2(gl_FragCoord.xy)&3;float ph=float((m.x*5+m.y*2+m.x*m.y*4)&15)/16.*6.2832;\n"
" for(int i=0;i<12;i++){float k=(float(i)+.5)/12.,an=ph+float(i)*2.39996;vec2 u=mid(q0+vec2(cos(an),sin(an))*vec2(asp.x,1.)*R*sqrt(k)*(.3+.7*k));\n"
"  float z=far(u);if(z<=0.)continue;vec3 d=at(u,z)-p;float l=length(d);\n"
"  s+=max(0.,(dot(d,N)-(gr?.2:0.))/max(l,1e-6)-.12)*max(0.,1.-l/wr);}\n"
" o=vec4(clamp(1.-s*.26,0.,1.));}";
static const char fs_blur[] = HEAD
"in vec2 q;out vec4 o;uniform sampler2D ao;uniform vec2 px;\n" FAR
"void main(){float w=off(q),s=0.,n=0.;for(int y=-2;y<2;y++)for(int x=-2;x<2;x++){vec2 u=q+(vec2(x,y)+.5)*px;float k=off(u);\n"
" float m=max(0.,1.-abs(k-w)/(w*.04))+1e-3;s+=texture(ao,u).r*m;n+=m;}o=vec4(s/n);}";
/* the shading onto the picture, times two so that it can brighten: a light edge where something stands before a farther thing, towards the sun.
 * Ground that goes away flat gets farther as quickly near the horizon, but evenly: one over the distance is a straight line on any plane. */
static const char fs_shade[] = HEAD
"in vec2 q;out vec4 o;uniform sampler2D ao;uniform vec2 to;uniform float rim;\n" FAR
"void main(){float w=far(q);if((int(texture(g,q).w*255.+.5)&12)!=4||w<=0.){o=vec4(.5);return;}\n"
" float f=texture(ao,q).r,z=w/off(q+to),z2=w/off(q+to*.5),e=1.+z-2.*z2;\n"
" f*=1.+rim*(step(.0476,e)+step(e,-.0476)*.5);o=vec4(vec3(f*.5),.5);}";
/* outlines, onto the solid things before anything that is seen through or shines comes over them; then fog, as the DS has it */
#define DEPTHS "uniform vec2 dc;float ds(float z){return dc.x==0.?z:dc.x/((z*2.-1.+dc.y)*4096.);}\n"
static const char fs_edge[] = HEAD
"in vec2 q;out vec4 o;uniform sampler2D g,d;uniform vec3 ecol[8];uniform vec2 px;\n" DEPTHS
"void main(){int k=int(texture(g,q).z*255.+.5),id=k&63;if((k&64)==0)discard;float z=ds(texture(d,q).r);bool m=false;\n"
" for(int i=0;i<4;i++){vec2 u=q+px*vec2(float(i==0)-float(i==1),float(i==2)-float(i==3));\n"
"  float nz=ds(texture(d,u).r);int n=int(texture(g,u).z*255.+.5)&63;m=m||(n!=id&&z<nz);}\n"
" if(!m)discard;o=vec4(ecol[id>>3],1.);}";
static const char fs_post[] = HEAD
"in vec2 q;out vec4 o;uniform sampler2D c,g,d;\n" DEPTHS
"uniform int fogalpha;uniform vec4 fcol;uniform float dens[32];uniform float foff,fstep;\n"
"void main(){o=texture(c,q);int k=int(texture(g,q).z*255.+.5);float z=ds(texture(d,q).r);\n"
" if((k&128)!=0){float b=z*32768.,e;if(b<foff+fstep)e=dens[0];else if(fstep<=0.||b>=foff+fstep*32.)e=dens[31];\n"
"   else{float n=(b-foff)/fstep-1.;int i=int(n);e=mix(dens[i],dens[min(i+1,31)],fract(n));}\n"
"   float na=mix(o.a,fcol.a,e);vec3 r=o.a>0.?o.rgb/o.a:o.rgb;if(fogalpha==0)r=mix(r,fcol.rgb,e);o=vec4(r*na,na);}}";
static const char fs_rear[] = HEAD "in vec2 q;out vec4 o;uniform sampler2D c;uniform vec4 m;void main(){o=texture(c,fract(vec2((q.x-.5)*m.z+128.+m.x,192.-q.y*192.+m.y)/256.));o.rgb*=o.a;}";

/* a texture enlarged with a cubic filter, and painted: hd_tex.c's bicubic and kuwahara */
static const char fs_up[] = HEAD
"out vec4 o;uniform sampler2D t;uniform vec4 z;uniform vec2 rep;\n"
"vec4 wt(float f,float b){float c=(1.-b)*.5;vec4 d=vec4(1.+f,f,1.-f,2.-f),r;for(int i=0;i<4;i++){float x=d[i];\n"
" r[i]=(x<1.?(12.-9.*b-6.*c)*x*x*x+(-18.+12.*b+6.*c)*x*x+6.-2.*b:(-b-6.*c)*x*x*x+(6.*b+30.*c)*x*x+(-12.*b-48.*c)*x+8.*b+24.*c)/6.;}return r;}\n"
"int at(int v,int n,float r){return r>.5?(v+n)%n:clamp(v,0,n-1);}\n"
"void main(){vec2 p=gl_FragCoord.xy/z.z-.5,b=floor(p),f=p-b;vec4 wx=wt(f.x,z.w),wy=wt(f.y,z.w),ax=wt(f.x,1.),ay=wt(f.y,1.);vec4 s=vec4(0.);\n"
" for(int y=0;y<4;y++)for(int x=0;x<4;x++){vec4 c=texelFetch(t,ivec2(at(int(b.x)+x-1,int(z.x),rep.x),at(int(b.y)+y-1,int(z.y),rep.y)),0);s+=vec4(c.rgb*wx[x]*wy[y],c.a*ax[x]*ay[y]);}\n"
" o=clamp(s,0.,1.);}";
static const char fs_kuw[] = HEAD
"out vec4 o;uniform sampler2D t;uniform vec4 z;\n"
"int at(int v,int n,float r){return r>.5?(v+n)%n:clamp(v,0,n-1);}\n"
"void main(){ivec2 p=ivec2(gl_FragCoord.xy);float best=1e9;vec3 r=vec3(0.);\n"
" for(int q=0;q<4;q++){ivec2 a=p+ivec2((q&1)==1?0:-3,q>1?0:-3);vec3 s=vec3(0.),d=vec3(0.);\n"
"  for(int y=0;y<4;y++)for(int x=0;x<4;x++){vec3 c=texelFetch(t,ivec2(at(a.x+x,int(z.x),z.z),at(a.y+y,int(z.y),z.w)),0).rgb;s+=c;d+=c*c;}\n"
"  s/=16.;d=d/16.-s*s;float v=d.r+d.g+d.b;if(v<best-1e-6){best=v;r=s;}}\n"
" o=vec4(r,texelFetch(t,p,0).a);}";

static const char vs_pick[] = "#version 320 es\nvoid main(){gl_Position=vec4(float(gl_VertexID&1)*4.-1.,float(gl_VertexID>>1)*4.-1.,0.,1.);}";
static const char fs_pick[] = "#version 320 es\nprecision highp float;precision highp sampler2DMS;uniform sampler2DMS t;out vec4 o;void main(){o=texelFetch(t,ivec2(gl_FragCoord.xy),0);}";

/* rounding off pixel steps: Scale2x on the notes (see hd.c), which here are places in the picture as whole numbers */
static const char fs_grow[] = HEAD
"out uint o;uniform usampler2D rec,line,idx;uniform int first;\n"
"uint key(uint i){ivec2 p=ivec2(int(i&511u),int(i>>9));uvec2 r=texelFetch(rec,p,0).xy;uint fl=r.y>>24,ps=(r.y>>16)&255u;\n"
" if((texelFetch(line,ivec2(0,p.y),0).y&1u)!=0u&&ps==0u&&(fl&2u)!=0u)return 0xFFFFFFFFu;\n"
" return(r.x&0xFFFFu)|((r.y&255u)<<16)|(ps==0u?1u<<20:0u)|((fl&12u)<<21);}\n"
"uint at(ivec2 p){if(first==1){p=clamp(p,ivec2(0),ivec2(351,191));return uint(p.y*512+p.x);}return texelFetch(idx,clamp(p,ivec2(0),ivec2(703,383)),0).r;}\n"
"void main(){ivec2 f=ivec2(gl_FragCoord.xy),p=f>>1,s=(f&1)*2-1;uint e=at(p),H=at(p+ivec2(s.x,0)),V=at(p+ivec2(0,s.y)),H2=at(p-ivec2(s.x,0)),V2=at(p-ivec2(0,s.y));\n"
" uint kh=key(H),kv=key(V);o=(kh==kv&&kv!=key(V2)&&kh!=key(H2))?H:e;}";

static const char fs_screen[] = HEAD
"out vec4 o;uniform usampler2D rec,line,idx;uniform sampler2D c3;uniform vec4 v;uniform vec2 ext;uniform int smooth2,has3,kept;uniform sampler2D was;uniform vec2 grain,to;uniform vec4 lies;vec2 W;\n"
"vec3 c5(uint c){vec3 k=vec3(float(c&31u),float((c>>5)&31u),float((c>>10)&31u));return floor(k*8.+k/4.)/255.;}\n"
"vec3 show(uvec2 r,uvec4 H,vec4 t){if((has3&4)!=0)return t.rgb/max(t.a,.01);\n"
" uint id1=r.y&255u,id2=(r.y>>8)&255u,ps=(r.y>>16)&255u,fl=r.y>>24;vec3 c1=c5(r.x),c2=c5(r.x>>16);if(int(id1)==kept)c1=texture(was,W).rgb;if(int(id2)==kept)c2=texture(was,W).rgb;bool d3=false;float a=t.a;\n"
" vec3 c0=c1;\n"
" if((H.y&1u)!=0u&&(has3&1)!=0&&ps<2u&&a>.01){vec3 k=t.rgb/a;if(ps==0u){c2=c1;id2=id1;c1=k;id1=0u;d3=true;}else{c2=k;id2=0u;}}\n"
" uint B=H.x&0xFFFFu;float ea=float((H.y>>8)&31u)/16.,eb=float((H.y>>16)&31u)/16.,ey=float((H.y>>24)&31u)/16.;uint ef=(H.y>>1)&3u;\n"
" vec3 c=c1;bool f1=((B>>id1)&1u)!=0u,f2=((B>>(8u+id2))&1u)!=0u;\n"
" if((fl&1u)!=0u){\n"
"  if(id1==4u&&!d3&&(fl&12u)!=0u&&f2){float k=(float(fl>>4)+1.)/16.;c=(fl&8u)!=0u?mix(c2,c1,k):c1*ea+c2*eb;}\n"
"  else if(ef==1u&&f1&&f2&&!d3)c=c1*ea+c2*eb;\n"
"  else if(ef==2u&&f1)c=mix(c1,vec3(1.),ey);else if(ef==3u&&f1)c=c1*(1.-ey);}\n"
/* see-through 3D blends with a second target under it, whether it is a first one or not, and by its own alpha */
" if(d3&&f2)c=mix(c2,c,a);\n"
/* the smooth rim of a 3D shape lets what is behind it through, which the DS, without such rims, does only when told to; that is lit or darkened as it would be by itself. H.w: the scene has a ground of
 * its own everywhere, so there are no such rims, and what is not solid covers all the same */
" else if(d3&&a<1.&&H.w==0u){if((fl&1u)!=0u&&((B>>id2)&1u)!=0u)c0=ef==2u?mix(c0,vec3(1.),ey):ef==3u?c0*(1.-ey):c0;c=mix(c0,c,smoothstep(0.,1.,a));}\n"
" uint mb=H.z&255u;float mf=float((H.z>>8)&31u)/16.;if((has3&2)!=0)mb=0u;if(mb==1u)c=mix(c,vec3(1.),mf);else if(mb==2u)c*=1.-mf;return min(c,1.);}\n"
/* v: the picture's middle, and its pixels to one of the DS's, down and (w) across; d: the place on the DS's screen, which goes on beyond its edges */
"void main(){vec2 d=vec2((gl_FragCoord.x-v.x)/v.w,(gl_FragCoord.y-v.y)/v.z)+vec2(128.,96.);\n"
" if(abs(d.y-96.)>96.){o=vec4(0.,0.,0.,1.);return;}\n"
" W=grain.x*grain.y>1.?floor(d/grain)*grain+.5:d;W=vec2(dot(lies.xy,W),dot(lies.zw,W))+to;W=((W-vec2(128.,96.))*v.wz+v.xy)/vec2(textureSize(was,0));\n"
" float q=smooth2==1?4.:1.;vec2 g=vec2(d.x+48.,d.y)*q-.5,b=floor(g),f=clamp((g-b-.5)*max(v.wz/q,1.)+.5,0.,1.);vec3 s=vec3(0.);\n"
" int ly=clamp(int(d.y),0,191);uvec4 H=texelFetch(line,ivec2(0,ly),0);vec4 t=vec4(0.);\n"
" if((has3&1)!=0&&(H.y&1u)!=0u){float ho=float((H.x>>16)&511u);if(ho>=256.)ho-=512.;vec2 u=vec2((d.x+ho-128.)/(2.*ext.y)+.5,1.-d.y/192.);if(u.x>=0.&&u.x<=1.)t=texture(c3,u);}\n"
/* four places round it; most often they are the same in all that shows, and then one of them is worked out for all */
" uvec2 R,R0;float m0=0.;uint j,j0=0u;\n"
" for(int i=0;i<4;i++){ivec2 k=ivec2(b)+ivec2(i&1,i>>1);float m=((i&1)==1?f.x:1.-f.x)*((i>>1)==1?f.y:1.-f.y);if(m<=0.)continue;\n"
"  bool far=k.x<0||k.x>=352*int(q);k=clamp(k,ivec2(0),ivec2(352,192)*int(q)-1);\n"
"  if(q>1.){j=texelFetch(idx,k,0).r;if(m0>0.&&j==j0&&!far){m0+=m;continue;}k=ivec2(int(j&511u),int(j>>9));}R=texelFetch(rec,k,0).xy;\n"
/* further out than the 2D is known the 3D goes on alone */
"  if(far&&(has3&1)!=0&&((R.y>>16)&255u)<3u)R.y&=0xFF00FFFFu;\n"
/* some games hide the outermost column of the 3D, which is seen on no DS but would be a black line in the middle of this picture */
"  else if(ext.x>128.&&k.x>47&&k.x<304&&(k.x<51||k.x>300)&&(has3&1)!=0&&(R.y&0xFF00FFu)==0x30005u){uvec2 J=texelFetch(rec,ivec2(k.x<176?k.x+5:k.x-5,k.y),0).xy;if((J.y>>16&255u)==0u)R=J;}\n"
"  if(m0==0.){R0=R;m0=m;j0=far?0xFFFFFFFFu:j;}else if(R==R0)m0+=m;else s+=show(R,H,t)*m;}\n"
" if(m0>0.)s+=show(R0,H,t)*m0;\n"
" o=vec4(s,1.);}";
#define WIDE (SCREEN_W + 2 * SIDE)      /* the columns the 2D layers are known for */
typedef struct { GLuint p; GLint u[40]; float is[40][16]; u8 n[40]; } Prog;      /* is: what the chip has for them, n numbers each */
static int depth_w, es32;             /* es32: OpenGL ES 3.2, which can smooth edges the way this needs */
float gl_noise;                         /* tests: depths off by up to this much, in distance, to find surfaces that share a place */
enum { U_P, U_VP, U_L, U_BIAS, U_TOON, U_MODE, U_HASTEX, U_HIGH, U_CUTOUT, U_PART, U_WBUF, U_LIT, U_ALPHA, U_REF, U_ID, U_SHADE, U_SMAP, U_SUN, U_PULL, U_TSIZE, U_NOISE, U_ROLL, U_GROUND, U_OWN, U_SUNV, U_ROOM, U_FAR, U_RIM, U_CON, U_PX, U_ECOL };
static const char *const scene_names[] = {"P", "vp", "L", "bias", "toon", "mode", "hastex", "high", "cutout", "part", "wbuf", "lit", "alpha", "ref", "id", "shade", "smap", "sun", "pull", "tsize", "noise", "roll", "ground", "own", "sunv", "room", "un", "rim", "con", "px", "ecol", 0};
static GLuint p_solid; static GLint u_solid;
static Prog scenes[3], sunp;            /* scenes[1] writes the DS's own kind of depth, which is slower; [2] is for what has no holes: a chip can then
                                         * leave out what lies hidden before it is drawn */
static int solid_only;
#define MID 1024
static GLuint p_up, p_kuw, f_tex, t_mid, p_ao, p_blur, p_shade, p_come, p_edge, p_post, p_rear, p_grow, p_screen;

static GLuint shader(GLenum kind, const char *src) {
    GLuint s = glCreateShader(kind);
    GLint ok = 0;
    const char *part[3] = {src[0] == '#' ? "" : es32 ? depth_w ? "#version 320 es\n#define SAMPLES\n#define DEPTHW\n" : "#version 320 es\n#define SAMPLES\n" : depth_w ? VERSION "#define DEPTHW\n" : VERSION, solid_only ? "#define SOLID\n" : "", src};
    glShaderSource(s, 3, part, 0); glCompileShader(s); glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char l[800] = ""; glGetShaderInfoLog(s, sizeof l, 0, l); fprintf(stderr, "hd: a shader does not compile: %s\n%.200s\n", l, src + sizeof HEAD - 1); return 0; }
    return s;
}
static GLuint program(const char *vs, const char *fs) {
    GLuint a = shader(GL_VERTEX_SHADER, vs), b = shader(GL_FRAGMENT_SHADER, fs), p;
    GLint ok = 0;
    if (!a || !b) return 0;
    p = glCreateProgram();
    glAttachShader(p, a); glAttachShader(p, b); glLinkProgram(p); glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { char l[800] = ""; glGetProgramInfoLog(p, sizeof l, 0, l); fprintf(stderr, "hd: a shader program does not link: %s\n", l); return 0; }
    return p;
}
static GLint uni(GLuint p, const char *n) {      /* n: always a text of this file, so where it lies says which one it is; a program is never deleted */
    static struct { GLuint p; const char *n; GLint at; } known[256];
    u32 h = (p * 0x9E3779B1u ^ (u32)(uintptr_t)n * 0x85EBCA77u) >> 24;
    for (int i = 0; i < 256; i++, h = (h + 1) & 255) {
        if (known[h].p == p && known[h].n == n) return known[h].at;
        if (!known[h].p) { known[h].p = p; known[h].n = n; return known[h].at = glGetUniformLocation(p, n); }
    }
    return glGetUniformLocation(p, n);
}
/* A number of the program in use, sent only when it is not there already: most stay as they are from one run to the next. */
static int is_new(Prog *p, int u, int n, const void *v) {
    if (p->n[u] == n && !memcmp(p->is[u], v, (size_t)n * 4)) return 0;
    p->n[u] = (u8)n; memcpy(p->is[u], v, (size_t)n * 4);
    return 1;
}
static void put_i(Prog *p, int u, GLint v) { if (is_new(p, u, 1, &v)) glUniform1i(p->u[u], v); }
static void put_f(Prog *p, int u, float v) { if (is_new(p, u, 1, &v)) glUniform1f(p->u[u], v); }
static void put_2(Prog *p, int u, float x, float y) { const float v[2] = {x, y}; if (is_new(p, u, 2, v)) glUniform2f(p->u[u], x, y); }
static void put_3(Prog *p, int u, float x, float y, float z) { const float v[3] = {x, y, z}; if (is_new(p, u, 3, v)) glUniform3fv(p->u[u], 1, v); }
static void put_4(Prog *p, int u, float x, float y, float z, float w) { const float v[4] = {x, y, z, w}; if (is_new(p, u, 4, v)) glUniform4f(p->u[u], x, y, z, w); }
static void put_m(Prog *p, int u, const float *m) { if (is_new(p, u, 16, m)) glUniformMatrix4fv(p->u[u], 1, 0, m); }
static void sampler(GLuint p, const char *n, int unit) { glUseProgram(p); glUniform1i(uni(p, n), unit); }

/* ---- pictures to draw into ---- */
static void (*mask_one)(GLuint, GLboolean, GLboolean, GLboolean, GLboolean);     /* glColorMaski, or NULL */
static void (*tex_samples)(GLenum, GLsizei, GLenum, GLsizei, GLsizei, GLboolean);
static GLuint p_pick, r_col, r_ds, t_mattr, f_ms, f_msb, f_pick;     /* the same picture with four samples a pixel */
static int M3;                          /* it has them */
static int W3, H3, WA, HA;              /* the 3D picture's size; contact shading's */
static float ext3;                      /* half its width in DS pixels */
static GLuint t_small, t_sds, f_small;    /* the shapes alone: normals, numbers and distances for the contact shading, at half the size, or for outlines, at all of it */
static int SW, SH;
static GLuint t_col, t_attr, t_ds, t_out, t_ao, t_ao2, t_sun, t_white, t_rear, fbo_a, fbo_b, f_out, f_ao, f_ao2, f_sun;
static GLuint t_rec[2], t_line[2], t_i1[2], t_i2[2], f_i1[2], f_i2[2], vbo, vbo_f, vbo_k, ebo, vao, vao0, vao_k;
#define SUN 2048

static GLuint tex2d(GLenum in, int w, int h, GLenum fmt, GLenum type, const void *px, GLenum filter) {
    GLuint t;
    glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, (GLint)in, w, h, 0, fmt, type, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)filter); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}
static GLuint target(GLuint fbo, GLuint c0, GLuint c1, GLuint ds, GLenum dsat, int *bad) {
    if (!fbo) glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    static const GLenum both[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1}, none[1] = {GL_NONE};
    if (c0) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, c0, 0);
    if (c1) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, c1, 0);
    if (ds) glFramebufferTexture2D(GL_FRAMEBUFFER, dsat, GL_TEXTURE_2D, ds, 0);
    glDrawBuffers(c1 ? 2 : 1, c0 ? both : none);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) *bad = 1;
    return fbo;
}
static int size3d(int w, int h, int samples) {
    int bad = 0;
    if (w == W3 && h == H3 && M3 == samples) return 0;
    GLuint old[8] = {t_col, t_attr, t_ds, t_out, t_ao, t_ao2, t_small, t_sds};
    if (t_col) glDeleteTextures(8, old);
    W3 = w; H3 = h; WA = w / 4 > 480 ? w / 4 : w / 2; HA = WA == w / 2 ? h / 2 : h / 4;
    t_col = tex2d(GL_RGBA8, w, h, GL_RGBA, GL_UNSIGNED_BYTE, 0, GL_LINEAR);
    t_attr = tex2d(GL_RGBA8, w, h, GL_RGBA, GL_UNSIGNED_BYTE, 0, GL_NEAREST);
    t_ds = tex2d(GL_DEPTH24_STENCIL8, w, h, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, 0, GL_NEAREST);
    t_out = tex2d(GL_RGBA8, w, h, GL_RGBA, GL_UNSIGNED_BYTE, 0, GL_LINEAR);
    t_ao = tex2d(GL_R8, WA, HA, GL_RED, GL_UNSIGNED_BYTE, 0, GL_LINEAR);
    t_ao2 = tex2d(GL_R8, WA, HA, GL_RED, GL_UNSIGNED_BYTE, 0, GL_LINEAR);
    fbo_a = target(fbo_a, t_col, t_attr, t_ds, GL_DEPTH_STENCIL_ATTACHMENT, &bad);
    fbo_b = target(fbo_b, t_col, 0, t_ds, GL_DEPTH_STENCIL_ATTACHMENT, &bad);
    f_out = target(f_out, t_out, 0, 0, 0, &bad);
    if (r_col) { glDeleteRenderbuffers(1, &r_col); glDeleteRenderbuffers(1, &r_ds); glDeleteTextures(1, &t_mattr); r_col = 0; }
    M3 = samples;
    if (samples) {
        glGenRenderbuffers(1, &r_col); glBindRenderbuffer(GL_RENDERBUFFER, r_col); glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_RGBA8, w, h);
        glGenRenderbuffers(1, &r_ds); glBindRenderbuffer(GL_RENDERBUFFER, r_ds); glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_DEPTH24_STENCIL8, w, h);
        glGenTextures(1, &t_mattr); glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, t_mattr); tex_samples(GL_TEXTURE_2D_MULTISAMPLE, 4, GL_RGBA8, w, h, 1);
        for (int i = 0; i < 2; i++) {
            GLuint *f = i ? &f_msb : &f_ms;
            static const GLenum both[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
            if (!*f) glGenFramebuffers(1, f);
            glBindFramebuffer(GL_FRAMEBUFFER, *f);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, r_col); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, r_ds);
            if (!i) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D_MULTISAMPLE, t_mattr, 0);
            glDrawBuffers(i ? 1 : 2, both);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) bad = 1;
        }
        f_pick = target(f_pick, t_attr, 0, 0, 0, &bad);
    }
    t_small = t_sds = 0; SW = SH = 0;
    f_ao = target(f_ao, t_ao, 0, 0, 0, &bad); f_ao2 = target(f_ao2, t_ao2, 0, 0, 0, &bad);
    return bad;
}

/* ---- the chip's time ---- */
#define NQ 32
static GLuint query[NQ]; static u32 q_made, q_read; static int timer, q_open; static double q_ms;
static void clock_in(void) { if (timer && q_made - q_read < NQ && !q_open) { glBeginQuery(GL_TIME_ELAPSED_EXT, query[q_made % NQ]); q_open = 1; } }
static void clock_out(void) { if (q_open) { glEndQuery(GL_TIME_ELAPSED_EXT); q_open = 0; q_made++; } }
double hdgl_spent(void) { double t = q_ms; q_ms = 0; return t; }
static void clock_read(void) {
    while (q_read != q_made) {
        u32 v = 0;
        glGetQueryObjectuiv(query[q_read % NQ], GL_QUERY_RESULT_AVAILABLE, &v);
        if (!v) break;
        glGetQueryObjectuiv(query[q_read++ % NQ], GL_QUERY_RESULT, &v);
        if (v < 200000000) q_ms += v * 1e-6;            /* some drivers return what cannot be: a time that ran backwards */
    }
}

static s64 began;
static s64 now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
s64 hdgl_began(void) { s64 t = began; began = 0; return t; }
static int current(void) { return eglMakeCurrent(dpy, idle, idle, ctx); }
static void full(GLuint fbo, int w, int h, GLuint prog);
static void bind(int unit, GLuint t);
/* A driver finishes a program when it is first drawn with, for the kind of picture it draws into and how it is blended. So each draws once here,
 * nothing or a single pixel that the first picture draws over, while nobody waits: the game's first scene would come late by all of them. */
static void first_use(void) {
    static const u32 none[3] = {0, 0, 0}; static const MeshVtx point[1];
#define ONE() glDrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_INT, 0)
    glBindVertexArray(vao); glBindBuffer(GL_ARRAY_BUFFER, vbo); glBufferData(GL_ARRAY_BUFFER, sizeof point, point, GL_STREAM_DRAW); glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof none, none, GL_STREAM_DRAW);
    glVertexAttribPointer(4, 3, GL_FLOAT, 0, sizeof(MeshVtx), (void *)offsetof(MeshVtx, p));
    glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST); glDisable(GL_STENCIL_TEST); glEnable(GL_DEPTH_TEST); glDepthMask(1); glDepthFunc(GL_LESS); bind(1, t_sun); bind(0, t_white);
    const GLuint sun[3] = {p_solid, sunp.p, p_come};
    glBindFramebuffer(GL_FRAMEBUFFER, f_sun); glViewport(0, 0, SUN, SUN); glEnable(GL_POLYGON_OFFSET_FILL);
    for (int k = 0; k < 3; k++) { glUseProgram(sun[k]); ONE(); }
    glDisable(GL_POLYGON_OFFSET_FILL); glEnable(GL_STENCIL_TEST); glStencilFunc(GL_ALWAYS, 0, 0x7F); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE); glStencilMask(0x7F); glViewport(0, 0, W3, H3);
    for (int k = 0; k < 3; k++) {
        glUseProgram(scenes[k].p); glBindFramebuffer(GL_FRAMEBUFFER, fbo_a); ONE();
        if (k == 2) continue;           /* what can be seen through */
        glBindFramebuffer(GL_FRAMEBUFFER, fbo_b); glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); glDepthMask(0); ONE(); glDepthMask(1); glDisable(GL_BLEND);
    }
    glDisable(GL_STENCIL_TEST); glDisable(GL_DEPTH_TEST);
    const struct { GLuint f, p, t[4]; int blend; } all[] = {{f_tex, p_up, {t_white}}, {f_tex, p_kuw, {t_white}}, {f_ao, p_ao, {t_attr, 0, t_ds}}, {f_ao2, p_blur, {t_attr, t_ao, t_ds}}, {fbo_b, p_shade, {t_attr, t_ao2, t_ds}, 1}, {fbo_b, p_edge, {0, t_attr, t_ds}},
        {fbo_b, p_rear, {t_white}}, {f_out, p_post, {t_col, t_attr, t_ds}}, {f_i1[0], p_grow, {t_rec[0], t_line[0], t_i2[0]}}, {f_tex, p_screen, {t_rec[0], t_line[0], t_i2[0], t_out}}};
    for (u32 i = 0; i < sizeof all / sizeof *all; i++) {
        for (int k = 0; k < 4; k++) bind(k, all[i].t[k]);
        full(all[i].f, 1, 1, all[i].p);
        if (all[i].blend) { glEnable(GL_BLEND); glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR); glColorMask(1, 1, 1, 0); }
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glDisable(GL_BLEND); glColorMask(1, 1, 1, 1);
    }
    for (int k = 0; k < 4; k++) bind(k, 0);
    glFlush();
    while (glGetError()) {}             /* no harm: what matters is checked where it is used */
}
int hdgl_open(void *display, void *cfg, void *share) {
    const EGLint three[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE}, tiny[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
    dpy = display;
    ctx = eglCreateContext(dpy, cfg, share, three);
    idle = eglCreatePbufferSurface(dpy, cfg, tiny);         /* none is fine too: hires_gl.c looked whether a context needs one */
    if (!ctx || !current()) goto no;
    fprintf(stderr, "hd: drawing with %s, %s\n", (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));
    {
        GLint a = 0, b = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &a); glGetIntegerv(GL_MINOR_VERSION, &b);
        es32 = a > 3 || (a == 3 && b >= 2);
        void *f = es32 ? eglGetProcAddress("glColorMaski") : 0;
        memcpy(&mask_one, &f, sizeof f);
        f = es32 ? eglGetProcAddress("glTexStorage2DMultisample") : 0;
        memcpy(&tex_samples, &f, sizeof f);
        es32 = f && (p_pick = program(vs_pick, fs_pick));
        if (es32) sampler(p_pick, "t", 0);
    }
    for (int k = 0; k < 3; k++) {
        depth_w = k == 1; solid_only = k == 2;
        scenes[k].p = program(vs_scene, fs_scene);
        solid_only = 0;
        if (!scenes[k].p) { if (!es32) goto no; es32 = 0; k = -1; continue; }      /* without the smooth edges, then */
        for (int i = 0; scene_names[i]; i++) scenes[k].u[i] = uni(scenes[k].p, scene_names[i]);
        sampler(scenes[k].p, "tex", 0); sampler(scenes[k].p, "sh", 1); sampler(scenes[k].p, "ao", 2); sampler(scenes[k].p, "d0", 3); sampler(scenes[k].p, "g0", 4);
    }
    depth_w = 0;
    if (!(p_up = program(vs_full, fs_up)) || !(p_kuw = program(vs_full, fs_kuw)) || !(sunp.p = program(vs_sun, fs_sun)) || !(p_solid = program(vs_sun, fs_none)) || !(p_ao = program(vs_full, fs_ao)) || !(p_blur = program(vs_full, fs_blur)) || !(p_shade = program(vs_full, fs_shade)) ||
        !(p_come = program(vs_sun, fs_come)) || !(p_edge = program(vs_full, fs_edge)) || !(p_post = program(vs_full, fs_post)) || !(p_rear = program(vs_full, fs_rear)) || !(p_grow = program(vs_full, fs_grow)) || !(p_screen = program(vs_full, fs_screen))) goto no;
    sampler(p_up, "t", 0); sampler(p_kuw, "t", 0);
    sunp.u[U_L] = uni(sunp.p, "L"); u_solid = uni(p_solid, "L");
    sampler(sunp.p, "tex", 0); sampler(p_ao, "g", 0); sampler(p_ao, "d0", 2); sampler(p_blur, "d0", 2); sampler(p_shade, "d0", 2); sampler(p_blur, "ao", 1); sampler(p_blur, "g", 0); sampler(p_shade, "ao", 1); sampler(p_shade, "g", 0);
    sampler(p_come, "tex", 0); sampler(p_edge, "g", 1); sampler(p_edge, "d", 2); sampler(p_post, "c", 0); sampler(p_post, "g", 1); sampler(p_post, "d", 2); sampler(p_rear, "c", 0); sampler(p_grow, "rec", 0); sampler(p_grow, "line", 1); sampler(p_grow, "idx", 2);
    sampler(p_screen, "rec", 0); sampler(p_screen, "line", 1); sampler(p_screen, "idx", 2); sampler(p_screen, "c3", 3); sampler(p_screen, "was", 4);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    { const char *e = (const char *)glGetString(GL_EXTENSIONS); timer = e && strstr(e, "GL_EXT_disjoint_timer_query"); if (timer) glGenQueries(NQ, query); }
    int bad = 0;
    const u32 white = ~0u;
    t_white = tex2d(GL_RGBA8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &white, GL_NEAREST);
    t_sun = tex2d(GL_DEPTH_COMPONENT24, SUN, SUN, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, 0, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    f_sun = target(0, 0, 0, t_sun, GL_DEPTH_ATTACHMENT, &bad);
    for (int e = 0; e < 2; e++) {
        t_rec[e] = tex2d(GL_RG32UI, WIDE, 192, GL_RG_INTEGER, GL_UNSIGNED_INT, 0, GL_NEAREST);
        t_line[e] = tex2d(GL_RGBA32UI, 1, 192, GL_RGBA_INTEGER, GL_UNSIGNED_INT, 0, GL_NEAREST);
        t_i1[e] = tex2d(GL_R32UI, WIDE * 2, 384, GL_RED_INTEGER, GL_UNSIGNED_INT, 0, GL_NEAREST);
        t_i2[e] = tex2d(GL_R32UI, WIDE * 4, 768, GL_RED_INTEGER, GL_UNSIGNED_INT, 0, GL_NEAREST);
        f_i1[e] = target(0, t_i1[e], 0, 0, 0, &bad); f_i2[e] = target(0, t_i2[e], 0, 0, 0, &bad);
    }
    glGenVertexArrays(1, &vao_k); glBindVertexArray(vao_k); glGenBuffers(1, &vbo_k); glBindBuffer(GL_ARRAY_BUFFER, vbo_k);
    glVertexAttribPointer(4, 3, GL_FLOAT, 0, sizeof(KeepVtx), 0); glEnableVertexAttribArray(4); glVertexAttribPointer(2, 2, GL_FLOAT, 0, sizeof(KeepVtx), (void *)offsetof(KeepVtx, uv)); glEnableVertexAttribArray(2);
    glGenVertexArrays(1, &vao0); glGenVertexArrays(1, &vao); glBindVertexArray(vao);
    glGenBuffers(1, &ebo); glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo); glGenBuffers(1, &vbo_f); glGenBuffers(1, &vbo); glBindBuffer(GL_ARRAY_BUFFER, vbo);
    for (GLuint i = 0; i < 6; i++) glEnableVertexAttribArray(i);
    glVertexAttribPointer(5, 4, GL_UNSIGNED_BYTE, 0, sizeof(MeshVtx), (void *)offsetof(MeshVtx, lim));
    glVertexAttribPointer(0, 3, GL_FLOAT, 0, sizeof(MeshVtx), (void *)offsetof(MeshVtx, p)); glVertexAttribPointer(1, 3, GL_SHORT, 1, sizeof(MeshVtx), (void *)offsetof(MeshVtx, n));
    glVertexAttribPointer(2, 2, GL_FLOAT, 0, sizeof(MeshVtx), (void *)offsetof(MeshVtx, uv)); glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, 1, sizeof(MeshVtx), (void *)offsetof(MeshVtx, c));
    t_mid = tex2d(GL_RGBA8, MID, MID, GL_RGBA, GL_UNSIGNED_BYTE, 0, GL_NEAREST);
    f_tex = target(0, t_mid, 0, 0, 0, &bad);
    if (es32 && (size3d(512, 384, 1) || glGetError())) { es32 = 0; M3 = 0; W3 = 0; fprintf(stderr, "hd: no smooth edges on this graphics chip\n"); }
    if (size3d(512, 384, 0)) bad = 1;
    if (bad || glGetError()) { fprintf(stderr, "hd: this graphics chip lacks a picture format\n"); goto no; }
    first_use();
    return 0;
no:
    fprintf(stderr, "hd: no remastered picture on this graphics chip (%x)\n", (unsigned)eglGetError());
    return 1;
}
static void full(GLuint fbo, int w, int h, GLuint prog) { glBindFramebuffer(GL_FRAMEBUFFER, fbo); glViewport(0, 0, w, h); glUseProgram(prog); glBindVertexArray(vao0); }
/* ... all of it is drawn over: what the target held need not come back into the chip's tiles */
static void fresh(GLuint fbo, int w, int h, GLuint prog) { static const GLenum c[1] = {GL_COLOR_ATTACHMENT0}; full(fbo, w, h, prog); glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, c); }
static void bind(int unit, GLuint t) { glActiveTexture(GL_TEXTURE0 + (GLenum)unit); glBindTexture(GL_TEXTURE_2D, t); }
static pthread_mutex_t dead_mu = PTHREAD_MUTEX_INITIALIZER;
static u32 dead[1024], ndead;
void gl_forget(u32 name) { pthread_mutex_lock(&dead_mu); if (ndead < 1024) dead[ndead++] = name; pthread_mutex_unlock(&dead_mu); }

/* The filters of hd_tex.c on the chip: a texture is enlarged and painted in the frame that first shows it. */
static void make_texture(HdTex *t, int filter) {
    if (t->gl && t->gl_built == filter + 1) return;
    glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_STENCIL_TEST); glDisable(GL_SCISSOR_TEST); glColorMask(1, 1, 1, 1);
    int k = t->lv[0] ? t->kshift : hd_tex_grow(t, filter), paint = filter == HD_TEX_PAINTED && k && !t->lv[0], bad = 0;
    GLsizei w = (GLsizei)(t->w << k), h = (GLsizei)(t->h << k);
    glActiveTexture(GL_TEXTURE0);
    if (!t->gl) glGenTextures(1, &t->gl);
    glBindTexture(GL_TEXTURE_2D, t->gl);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter == HD_TEX_ORIGINAL ? GL_NEAREST : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY, 8);
    if (t->lv[0] || (!k && !t->holes)) glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, t->lv[0] ? t->lv[0] : t->raw);
    else if (!k) {                      /* what is clear takes its neighbours' colour, or a dark rim would show */
        u32 *src = malloc((size_t)w * (size_t)h * 4);
        if (!src) return;
        memcpy(src, t->raw, (size_t)w * (size_t)h * 4);
        hd_tex_bleed(src, t->w, t->h);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, src);
        free(src);
    } else {
        u32 *src = malloc((size_t)t->w * t->h * 4);
        if (!src) return;
        memcpy(src, t->raw, (size_t)t->w * t->h * 4);
        hd_tex_bleed(src, t->w, t->h);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
        GLuint small = tex2d(GL_RGBA8, (int)t->w, (int)t->h, GL_RGBA, GL_UNSIGNED_BYTE, src, GL_NEAREST);
        free(src);
        /* a long strip (all steps of a walk one below the other) grows beyond the usual scratch picture: it gets one of its own */
        const GLuint mid = paint && (w > MID || h > MID) ? tex2d(GL_RGBA8, w, h, GL_RGBA, GL_UNSIGNED_BYTE, 0, GL_NEAREST) : t_mid;
        target(f_tex, paint ? mid : t->gl, 0, 0, 0, &bad);
        full(f_tex, w, h, p_up); bind(0, small);
        glUniform4f(uni(p_up, "z"), (float)t->w, (float)t->h, (float)(1 << k), paint ? .7f : .2f); glUniform2f(uni(p_up, "rep"), (float)(t->wrap & 1), (float)(t->wrap >> 1 & 1));
        glDrawArrays(GL_TRIANGLES, 0, 3);
        if (paint) {
            target(f_tex, t->gl, 0, 0, 0, &bad);
            full(f_tex, w, h, p_kuw); bind(0, mid);
            glUniform4f(uni(p_kuw, "z"), (float)w, (float)h, (float)(t->wrap & 1), (float)(t->wrap >> 1 & 1));
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        glDeleteTextures(1, &small);
        if (mid != t_mid) glDeleteTextures(1, &mid);
        bind(0, t->gl);
    }
    glGenerateMipmap(GL_TEXTURE_2D);
    t->gl_built = filter + 1; t->gl_wrap = -1;
}
static void use_texture(HdTex *t, int wrap) {
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, t ? t->gl : t_white);
    if (!t || t->gl_wrap == wrap) return;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, !(wrap & 1) ? GL_CLAMP_TO_EDGE : wrap & 4 ? GL_MIRRORED_REPEAT : GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, !(wrap & 2) ? GL_CLAMP_TO_EDGE : wrap & 8 ? GL_MIRRORED_REPEAT : GL_REPEAT);
    t->gl_wrap = wrap;
}

/* ---- the 3D picture ---- */
static u32 rd32r(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static u32 rd16r(const u8 *p) { u16 v; memcpy(&v, p, 2); return v; }
static float five(u32 v) { return (float)(v & 31) / 31.0f; }

/* The sun's view of what the camera sees: a matrix from view space to its map. 0 when there is nothing to cast. */
static float ten(const float *P) { return P[11] != 0 ? -P[10] / P[11] : P[10]; }       /* depth is P[14] / w less this, whatever the scale of w */
static int which_view;                  /* as scene_view has it */
static u8 outside[GEO_POLYS + 1];        /* by run: all of its shadow falls where nobody looks */
/* used: the part of the map that is looked at, as places on it (from left, bottom, to right, top) */
static int sun_view(const Mesh *m, const float *sun, const float *tile, float *L, float *texel, int *used) {
    float s[3], r[3], u[3], l = sqrtf(sun[0] * sun[0] + sun[1] * sun[1] + sun[2] * sun[2]);
    for (int i = 0; i < 3; i++) s[i] = sun[i] / (l > 0 ? l : 1);
    const float *up = m->up;
    r[0] = up[1] * s[2] - up[2] * s[1]; r[1] = up[2] * s[0] - up[0] * s[2]; r[2] = up[0] * s[1] - up[1] * s[0];
    l = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    if (l < 1e-3f) { r[0] = 1; r[1] = r[2] = 0; l = 1; }
    for (int i = 0; i < 3; i++) r[i] /= l;
    u[0] = s[1] * r[2] - s[2] * r[1]; u[1] = s[2] * r[0] - s[0] * r[2]; u[2] = s[0] * r[1] - s[1] * r[0];
    /* What of it is in the picture, triangle by triangle, cut to the picture's edges as some are far larger than it; and how far away nearly all that
     * is, by the room it takes there, so that one far thing does not make the shadows of all others coarse. */
    static struct { float w, area, lo[2], hi[2]; } seen[65536];
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, far = 0, all = 0, bin[256] = {0};
    const float wide = ext3 / 128 * 1.08f, high = 1.08f;
    static float place[200000][6]; static u32 place_of[200000], seen_run;
    static float reach[GEO_POLYS + 1][4]; float look[4] = {1e30f, 1e30f, -1e30f, -1e30f};            /* across and along: of each run, and of all that a shadow can be seen on */
    u32 n = 0;
    for (u32 k = 0; k < m->nrun; k++) {
        const MeshRun *q = &m->run[k];
        if (q->flat || q->floor == 3 || (m->fade > .98f && (q->attr >> 4 & 3) == 3 && q->dark)) continue;
        const int only = q->late || q->seam == 1;               /* it casts none, but one may fall on it */
        const float *P = m->proj[q->proj]; float *run = reach[k];
        seen_run++; run[0] = run[1] = 1e30f; run[2] = run[3] = -1e30f;
        for (u32 i = q->first; i + 2 < q->first + q->count; i += 3) {
            float v[2][10][6];          /* x, y, w on the picture; place across, along and towards the sun's view */
            int c = 3, now = 0;
            for (int e = 0; e < 3; e++) {
                const u32 at = m->idx[i + (u32)e];
                float *o = place[at];               /* a corner is of one run only, and of some triangles in it */
                if (place_of[at] != seen_run) {
                    place_of[at] = seen_run;
                    const float *p = m->v[at].p, *f = m->f ? m->f[at] : p;
                    o[0] = p[0] * P[0] + p[1] * P[4] + p[2] * P[8] + P[12]; o[1] = p[0] * P[1] + p[1] * P[5] + p[2] * P[9] + P[13]; o[2] = p[0] * P[3] + p[1] * P[7] + p[2] * P[11] + P[15];
                    o[3] = f[0] * r[0] + f[1] * r[1] + f[2] * r[2]; o[4] = f[0] * u[0] + f[1] * u[1] + f[2] * u[2]; o[5] = f[0] * s[0] + f[1] * s[1] + f[2] * s[2];
                    if (!only) for (int x = 0; x < 2; x++) { if (o[3 + x] < run[x]) run[x] = o[3 + x]; if (o[3 + x] > run[2 + x]) run[2 + x] = o[3 + x]; }
                    if (!only && o[5] < lo[2]) lo[2] = o[5];
                    if (!only && o[5] > hi[2]) hi[2] = o[5];
                }
                memcpy(v[0][e], o, sizeof v[0][e]);
            }
            const float (*V)[6] = (const float (*)[6])v[0];             /* all to one side of the picture */
            if ((V[0][0] > V[0][2] * wide && V[1][0] > V[1][2] * wide && V[2][0] > V[2][2] * wide) || (-V[0][0] > V[0][2] * wide && -V[1][0] > V[1][2] * wide && -V[2][0] > V[2][2] * wide) ||
                (V[0][1] > V[0][2] * high && V[1][1] > V[1][2] * high && V[2][1] > V[2][2] * high) || (-V[0][1] > V[0][2] * high && -V[1][1] > V[1][2] * high && -V[2][1] > V[2][2] * high)) continue;
            if (q->hidden) continue;
            if (only && V[0][3] >= look[0] && V[1][3] >= look[0] && V[2][3] >= look[0] && V[0][3] <= look[2] && V[1][3] <= look[2] && V[2][3] <= look[2] &&
                V[0][4] >= look[1] && V[1][4] >= look[1] && V[2][4] >= look[1] && V[0][4] <= look[3] && V[1][4] <= look[3] && V[2][4] <= look[3]) continue;        /* no more than is known already */
            for (int plane = 0; plane < 5 && c >= 3; plane++) {
                float d[10]; int in = 0, k2 = 0;
                for (int e = 0; e < c; e++) { const float *o = v[now][e]; d[e] = plane == 0 ? o[2] - 1e-3f : plane == 1 ? o[2] * wide - o[0] : plane == 2 ? o[2] * wide + o[0] : plane == 3 ? o[2] * high - o[1] : o[2] * high + o[1]; in += d[e] >= 0; }
                if (in == c) continue;
                for (int e = 0; in && e < c; e++) {
                    int g = (e + 1) % c;
                    if (d[e] >= 0) memcpy(v[!now][k2++], v[now][e], sizeof v[0][0]);
                    if ((d[e] >= 0) != (d[g] >= 0)) { float z = d[e] / (d[e] - d[g]); for (int a = 0; a < 6; a++) v[!now][k2][a] = v[now][e][a] + z * (v[now][g][a] - v[now][e][a]); k2++; }
                }
                now = !now; c = k2;
            }
            if (c < 3) continue;
            float area = 0, w = 0, l[2] = {1e30f, 1e30f}, g[2] = {-1e30f, -1e30f};
            for (int e = 0; e < c; e++) {
                const float *a = v[now][e], *b = v[now][(e + 1) % c];
                area += a[0] / a[2] * b[1] / b[2] - b[0] / b[2] * a[1] / a[2];
                if (a[2] > w) w = a[2];
                for (int x = 0; x < 2; x++) { if (a[3 + x] < l[x]) l[x] = a[3 + x]; if (a[3 + x] > g[x]) g[x] = a[3 + x]; }
            }
            for (int x = 0; x < 2; x++) { if (l[x] < look[x]) look[x] = l[x]; if (g[x] > look[2 + x]) look[2 + x] = g[x]; }
            if (only || n == 65536) continue;
            memcpy(seen[n].lo, l, sizeof l); memcpy(seen[n].hi, g, sizeof g);
            seen[n].w = w; seen[n].area = fabsf(area); all += seen[n].area;
            if (w > far) far = w;
            n++;
        }
    }
    if (!n || all <= 0) return 0;
    for (u32 i = 0; i < n; i++) bin[(int)(seen[i].w / far * 255.99f)] += seen[i].area;
    float cut = 0, sum = 0;
    for (int i = 0; i < 256; i++) if ((sum += bin[i]) >= all * .96f) { cut = far * (float)(i + 1) / 256; break; }
    for (u32 i = 0; i < n; i++) if (seen[i].w <= cut || !cut) for (int x = 0; x < 2; x++) { if (seen[i].lo[x] < lo[x]) lo[x] = seen[i].lo[x]; if (seen[i].hi[x] > hi[x]) hi[x] = seen[i].hi[x]; }
    float sx = hi[0] - lo[0], sy = hi[1] - lo[1], sz = hi[2] - lo[2];
    if (sx <= 0 || sy <= 0 || sz <= 0) return 0;
    /* In steps, so that someone who walks does not move the map a little under everything else's shadow: the size by halves of a doubling, with
     * room to shrink before it does, and the place by whole texels. */
    static float all_was[2][2], last[2];
    static int small_for[2][2];         /* it does not shrink and grow again as the view swings to and fro */
    float *was = all_was[which_view];
    static double gone[2];              /* how far the camera has moved, from where the tiles were in the last picture: the grid stays with the town */
    float home[2] = {0, 0};
    if (m->roll[2] > 0) {
        for (int k = 0; k < 2; k++) { float d = m->at[k] - last[k], T = tile[k]; d -= T * roundf(d / T); gone[k] += d; last[k] = m->at[k]; }
        home[0] = (float)(gone[0] * r[0] + gone[1] * r[2]); home[1] = (float)(gone[0] * u[0] + gone[1] * u[2]);
    } else for (int k = 0; k < 3; k++) { home[0] += m->home[k] * r[k]; home[1] += m->home[k] * u[k]; }
    for (int i = 0; i < 2; i++) {
        float *v = i ? &sy : &sx, step = exp2f(ceilf(log2f(*v * 1.02f) * 2) / 2);
        if (step < was[i] && (*v > was[i] * .5f || ++small_for[which_view][i] < 60)) step = was[i]; else small_for[which_view][i] = 0;
        if (*v > was[i] * .5f) small_for[which_view][i] = 0;
        hd_moved[i] += was[i] != step;
        was[i] = *v = step;
        float t = step / SUN, o = home[i] - floorf(home[i] / t) * t, c = floorf(((hi[i] + lo[i]) / 2 - o) / t) * t + o;
        lo[i] = c - step / 2; hi[i] = c + step / 2;
    }
    *texel = (sx > sy ? sx : sy) / SUN;
    /* With some room, as a shadow is soft and the ground's is looked up a little beside it. Beyond that the map stays empty. */
    for (int i = 0; i < 2; i++) {
        const float size = i ? sy : sx, more = size * .02f + .5f;
        look[i] -= more; look[2 + i] += more;
        const float a = (look[i] - lo[i]) / size * SUN, b = (look[2 + i] - lo[i]) / size * SUN;
        used[i] = a < 0 ? 0 : a > SUN ? SUN : (int)a; used[2 + i] = b < 0 ? 0 : b > SUN ? SUN : (int)b;
    }
    for (u32 k = 0; k < m->nrun; k++) { const float *run = reach[k]; outside[k] = run[0] > look[2] || run[2] < look[0] || run[1] > look[3] || run[3] < look[1]; }
    const float kx = 2 / sx, ky = 2 / sy, kz = -2 / sz;
    const float M[16] = {r[0] * kx, u[0] * ky, s[0] * kz, 0, r[1] * kx, u[1] * ky, s[1] * kz, 0, r[2] * kx, u[2] * ky, s[2] * kz, 0, -(hi[0] + lo[0]) / sx, -(hi[1] + lo[1]) / sy, (hi[2] + lo[2]) / sz, 1};
    memcpy(L, M, sizeof M);
    return 1;
}

static const GLint zero[1] = {0};
static int flat_only(const Mesh *m) { for (u32 i = 0; i < m->nrun; i++) if (!m->run[i].flat && !m->run[i].hidden) return 0; return 1; }
/* Some games leave the fog on with a density of nothing, or on nothing they draw. */
static int foggy(const Mesh *m, const u8 *regs, u32 rear) {
    int any = rear >> 15 & 1, dense = 0;
    for (int i = 0; i < 32; i++) dense |= regs[0x60 + i] & 127;
    for (u32 i = 0; i < m->nrun && !any; i++) any = !m->run[i].hidden && (m->run[i].attr >> 15 & 1);
    return any && dense;
}

/* A room seen through a door has a viewport of its own, in whole pixels, and a projection made for just that piece of the screen, which was not whole ones: a narrow piece at the
 * screen's edge would have the room, which goes on beside it, larger than it is by as much. Where the piece lies is told by its projection and the one of the picture. v: x, y, w, h */
static void exactly(const float *M, const float *Q, float v[4]) {
    if (M == Q || fabsf(M[11]) < 1e-6f || fabsf(Q[11]) < 1e-6f) return;
    float o[4];
    for (int k = 0; k < 2; k++) {
        const int d = k * 5, c = 8 + k; const float half = k ? 96 : 128;
        if (fabsf(Q[d]) < 1e-6f) return;
        float e[2]; for (int i = 0; i < 2; i++) { const float r = ((i ? 1.f : -1.f) - Q[c] / Q[11]) * Q[11] / Q[d]; e[i] = half + (k ? -half : half) * (M[d] / M[11] * r + M[c] / M[11]); }
        if (k) { const float t = e[0]; e[0] = e[1]; e[1] = t; }
        if (!(fabsf(e[0] - v[k]) < 2.5f && fabsf(e[1] - v[k] - v[2 + k]) < 2.5f && e[1] - e[0] > .5f)) return;
        o[k] = e[0]; o[2 + k] = e[1] - e[0];
    }
    memcpy(v, o, sizeof o);
}

static void blit(GLuint from, GLuint to, int w, int h, GLbitfield what) {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, from); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, to);
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, what, GL_NEAREST);
}
static Mesh mesh_;
const Mesh *hdgl_mesh(void) { return &mesh_; }
static void far_from(GLuint prog, const float *un, float asp, float p10, float wide) { glUseProgram(prog); glUniform4f(uni(prog, "un"), un[0], un[1], un[2], un[3]); glUniform2f(uni(prog, "asp"), asp, p10); glUniform1f(uni(prog, "wide"), wide); }
/* the contact shading into its own small picture, from normals and distances */
static void small_shade(GLuint attr, GLuint depth, const float *un, float asp, float p10, float wide) {
    far_from(p_ao, un, asp, p10, wide); far_from(p_blur, un, asp, p10, wide);
    fresh(f_ao, WA, HA, p_ao); bind(0, attr); bind(2, depth); glDrawArrays(GL_TRIANGLES, 0, 3);
    fresh(f_ao2, WA, HA, p_blur); bind(1, t_ao); glUniform2f(uni(p_blur, "px"), 1.0f / (float)WA, 1.0f / (float)HA); glDrawArrays(GL_TRIANGLES, 0, 3);
}
static int shapes_size(int w, int h) {     /* 0: not possible */
    if (SW == w && SH == h) return 1;
    int bad = 0; const GLuint old[2] = {t_small, t_sds};
    if (t_small) glDeleteTextures(2, old);
    t_small = tex2d(GL_RGBA8, w, h, GL_RGBA, GL_UNSIGNED_BYTE, 0, GL_NEAREST); t_sds = tex2d(GL_DEPTH_COMPONENT24, w, h, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, 0, GL_NEAREST);
    static const GLenum second[2] = {GL_NONE, GL_COLOR_ATTACHMENT1};
    if (!f_small) glGenFramebuffers(1, &f_small);
    glBindFramebuffer(GL_FRAMEBUFFER, f_small); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, t_small, 0); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, t_sds, 0);
    glDrawBuffers(2, second); bad = glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE;
    SW = w; SH = h;
    return !bad;
}
/* one sample's normal and distance of a picture that has four */
static void one_sample(int w, int h) {
    fresh(f_pick, w, h, p_pick); glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, t_mattr); glDrawArrays(GL_TRIANGLES, 0, 3);
    blit(f_ms, fbo_a, w, h, GL_DEPTH_BUFFER_BIT);
}
static GLuint draw3d(const HdSnap *n, const HdSettings *set, int w, int h) {     /* the picture's texture */
#define m mesh_
    u32 disp = n->disp3dcnt;
    HdSettings now = *set, *S = &now;
    which_view = n->line[0][96].screen == 1;
    scene_view(which_view); scene_step(n->step);
    if (S->indoors && !(rd32r(n->regs + 0x50) & 0x7FFF)) S->shadows = 0;
    if (size3d(w, h, es32 && (set->scale < 4 || (set->percent && set->percent <= 100)))) return 0;
    const GLuint f_a = M3 ? f_ms : fbo_a, f_b = M3 ? f_msb : fbo_b;
    hd_tex_custom(n->geo->tex, n->geo->npoly, S->textures);
    for (u32 i = 0; i < n->geo->npoly; i++) if (n->geo->tex[i]) make_texture(n->geo->tex[i], S->textures);
    pthread_mutex_lock(&dead_mu); if (ndead) glDeleteTextures((GLsizei)ndead, dead); ndead = 0; pthread_mutex_unlock(&dead_mu);
    m.frame = n->frame;
    mesh_build(n->geo, disp, S, &m);
    if (!began) began = now_ns();
    glBindVertexArray(vao); glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, (ptrdiff_t)(m.nv * sizeof *m.v), m.v, GL_STREAM_DRAW);
    glVertexAttribPointer(4, 3, GL_FLOAT, 0, sizeof(MeshVtx), (void *)offsetof(MeshVtx, p));
    if (m.f) { glBindBuffer(GL_ARRAY_BUFFER, vbo_f); glBufferData(GL_ARRAY_BUFFER, (ptrdiff_t)(m.nv * sizeof *m.f), m.f, GL_STREAM_DRAW); glVertexAttribPointer(4, 3, GL_FLOAT, 0, 0, 0); }
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (ptrdiff_t)(m.ni * sizeof *m.idx), m.idx, GL_STREAM_DRAW);

    float L[16] = {0}, texel = 0, l = sqrtf(S->sun[0] * S->sun[0] + S->sun[1] * S->sun[1] + S->sun[2] * S->sun[2]);
    float sun[3] = {S->sun[0] / l, S->sun[1] / l, S->sun[2] / l};
    if (m.roll[2] > 0) {                /* turned as the ground is in the middle of the picture */
        float c = -S->roll[0] / S->roll[2], s = sqrtf(c < 1 ? 1 - c * c : 0), y = sun[1];
        sun[1] = y * c + sun[2] * s; sun[2] = sun[2] * c - y * s;
    } else if (m.fade > 0) memcpy(sun, m.sun, sizeof sun);
    int used[4], cast = S->shadows && m.fade > 0 && sun_view(&m, sun, S->tile, L, &texel, used);
    glDisable(GL_BLEND); glDisable(GL_STENCIL_TEST); glDisable(GL_SCISSOR_TEST); glEnable(GL_DEPTH_TEST); glDepthMask(1); glDepthFunc(GL_LESS);
    if (cast) {
        glBindFramebuffer(GL_FRAMEBUFFER, f_sun); glViewport(0, 0, SUN, SUN); glClearDepthf(1); glClear(GL_DEPTH_BUFFER_BIT);
        glUseProgram(p_solid); glUniformMatrix4fv(u_solid, 1, 0, L); glUseProgram(sunp.p); glUniformMatrix4fv(sunp.u[U_L], 1, 0, L);
        u32 first = 0, len = 0, gap = 0;            /* gap: after them, others that cast nothing to be seen: taken along if more follow */
        glEnable(GL_SCISSOR_TEST); glScissor(used[0], used[1], used[2] - used[0], used[3] - used[1]);
#define SOLID_ONES() do { if (len) { glUseProgram(p_solid); glDrawElements(GL_TRIANGLES, (GLsizei)len, GL_UNSIGNED_INT, (const void *)(size_t)(first * 4)); } len = gap = 0; } while (0)
        glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(2, 4);
        for (u32 i = 0; i < m.nrun; i++) {
            const MeshRun *q = &m.run[i];
            if (q->late || q->flat || (q->attr >> 4 & 3) == 3) continue;
            if (q->seam == 1 || q->floor == 1 || q->floor == 3) continue;      /* the ground's rows do not quite meet: each would draw a line on the next */
            const int holes = q->tex && q->tex->cutout && (q->tex->holes || q->tex->lv[0]);
            if (outside[i]) { if (!holes && !q->young && len && first + len + gap == q->first) gap += q->count; continue; }
            if (q->young) {
                glUseProgram(p_come); glUniformMatrix4fv(uni(p_come, "L"), 1, 0, L); glUniform1f(uni(p_come, "much"), (float)q->young / 25); use_texture(holes ? q->tex : 0, q->wrap);
                glDrawElements(GL_TRIANGLES, (GLsizei)q->count, GL_UNSIGNED_INT, (const void *)(size_t)(q->first * 4));
                continue;
            }
            if (!holes) {               /* what has none needs no texture: neighbours go in one draw */
                if (len && first + len + gap != q->first) { SOLID_ONES(); }
                len += gap; gap = 0;
                if (!len) first = q->first;
                len += q->count;
                continue;
            }
            glUseProgram(sunp.p); use_texture(q->tex, q->wrap);
            glDrawElements(GL_TRIANGLES, (GLsizei)q->count, GL_UNSIGNED_INT, (const void *)(size_t)(q->first * 4));
        }
        SOLID_ONES();
        if (m.nkr) {                    /* what stands where the game sends nothing now */
            glBindVertexArray(vao_k); glBindBuffer(GL_ARRAY_BUFFER, vbo_k); glBufferData(GL_ARRAY_BUFFER, (ptrdiff_t)(m.nkv * sizeof *m.kv), m.kv, GL_STREAM_DRAW);
            for (u32 i = 0; i < m.nkr; i++) {
                const KeepRun *q = &m.kr[i];
                if (q->tex && !q->tex->gl) continue;
                float run[4] = {2, 2, -2, -2};
                for (u32 k = q->first; k < q->first + q->count; k++) for (int x = 0; x < 2; x++) { const float *v = m.kv[k].p, a = v[0] * L[x] + v[1] * L[4 + x] + v[2] * L[8 + x] + L[12 + x]; if (a < run[x]) run[x] = a; if (a > run[2 + x]) run[2 + x] = a; }
                if ((run[0] + 1) * (SUN / 2) > (float)used[2] || (run[2] + 1) * (SUN / 2) < (float)used[0] || (run[1] + 1) * (SUN / 2) > (float)used[3] || (run[3] + 1) * (SUN / 2) < (float)used[1]) continue;
                glUseProgram(q->tex ? sunp.p : p_solid);
                if (q->tex) use_texture(q->tex, (int)q->wrap);
                glDrawArrays(GL_TRIANGLES, (GLint)q->first, (GLsizei)q->count);
            }
            glBindVertexArray(vao);
        }
        glDisable(GL_POLYGON_OFFSET_FILL); glDisable(GL_SCISSOR_TEST);
    }

    /* behind everything */
    u32 cc = rd32r(n->regs + 0x50), cd = rd16r(n->regs + 0x54) & 0x7FFF;
    float ca = five(cc >> 16);
    const float c0[4] = {five(cc) * ca, five(cc >> 5) * ca, five(cc >> 10) * ca, ca}, a0[4] = {.5f, .5f, (float)((cc >> 24 & 63) | (cc >> 15 & 1) << 7) / 255, 0};
    float zclear = (float)((cd * 0x200 + (cd == 0x7FFF ? 0x1FF : 0)) / 16777215.0);
    /* The DS can sort by distance (W) or by Z. The chip's own depth sorts one view's distances the same way, exactly for surfaces that share a
     * plane, and lets it skip what is hidden; only several views in one picture need the distance written pixel by pixel. */
    int wbuf = n->geo->swap >> 1 & 1, own_depth = 0;
    const float *P0 = m.proj[m.main_proj];
    if (wbuf) {
        own_depth = P0[11] >= 0 || P0[14] == 0;
        for (u32 i = 0; i < m.nrun; i++) if (!m.run[i].hidden && m.run[i].proj != m.main_proj) own_depth = 1;
        if (!own_depth) { float wc = zclear * 4096, z = (P0[14] / (wc > 1e-3f ? wc : 1e-3f) - ten(P0)) * .5f + .5f; zclear = z < 0 ? 0 : z > 1 ? 1 : z; }
    }
    if (gl_noise > 0 && wbuf) { own_depth = 1; zclear = (float)((cd * 0x200 + (cd == 0x7FFF ? 0x1FF : 0)) / 16777215.0); }
    const int soft = S->shading && !flat_only(&m), fog = (disp & 0x80) && foggy(&m, n->regs, cc), edges = disp >> 5 & 1;
    /* The contact shading needs the shapes' distances before their colours are done. A chip that works in tiles would write out the whole picture, all of its samples,
     * and read it back after. So the shapes alone are drawn first, small, and the picture itself in one go. Fog is put on after all else. */
    int once = (soft || edges) && mask_one;
    for (u32 i = 0; i < m.nrun && once && !m.run[i].late; i++) {
        const MeshRun *q = &m.run[i]; if (q->hidden) continue;
        once = (q->attr >> 4 & 3) != 3 && !(((q->attr >> 14 & 1) || q->seam == 1) && m.proj[q->proj][11] >= 0);      /* those that need the stencil and several draws */
    }
    if (once) once = shapes_size(edges ? w : w / 2, edges ? h : h / 2);
    const int stay = (once || !(soft || edges)) && mask_one, asked = !stay && (soft || fog || edges);       /* asked: someone wants normals and distances once the solid ones are in; stay: no one, and what can be seen through goes on in the same pass */
    int late = 0, deep = 0, marks = 0;      /* marks: the stencil notes the solid ones: 1, and 2 where joints go; it stays set up from one to the next */
    const float *PM = m.proj[m.main_proj], ps = PM[11] < 0 ? -PM[11] : 1, wide = PM[11] < 0 ? -1 / PM[11] : 1;
    const float un[4] = {ext3 / 128 / (PM[0] != 0 ? PM[0] : 1) * ps, 1 / (PM[5] != 0 ? PM[5] : 1) * ps, own_depth || PM[11] >= 0 ? 0 : PM[14], zclear};
    const float sd = sqrtf(S->sun[0] * S->sun[0] + S->sun[1] * S->sun[1]) + 1e-6f, sk = 1.1f / 192, rim[3] = {S->sun[0] / sd * sk * (float)h / (float)w, S->sun[1] / sd * sk, .22f * (m.light * 1.6f > 1 ? 1 : m.light * 1.6f)};
    float ecol[24];
    for (int k = 0; k < 8; k++) { u32 c = rd16r(n->regs + 0x30 + 2 * k); ecol[k * 3] = five(c); ecol[k * 3 + 1] = five(c >> 5); ecol[k * 3 + 2] = five(c >> 10); }
    for (int first = once; first >= 0; first--) {
    const int tw = first ? SW : w, th = first ? SH : h;
    glBindFramebuffer(GL_FRAMEBUFFER, first ? f_small : f_a); glViewport(0, 0, tw, th); glStencilMask(255);
    if (first) { const float z1[1] = {zclear}; glClearBufferfv(GL_COLOR, 1, a0); glClearBufferfv(GL_DEPTH, 0, z1); }
    else { glClearBufferfv(GL_COLOR, 0, c0); glClearBufferfv(GL_COLOR, 1, a0); glClearBufferfi(GL_DEPTH_STENCIL, 0, zclear, 0); }
    if (!first && disp & 0x4000) {
        static u32 px[65536];
        for (int i = 0; i < 65536; i++) { u32 c = rd16r(n->rear + 2 * i), r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31; px[i] = (r << 3 | r >> 2) | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2) << 16 | (c >> 15 ? 0xFF000000u : 0); }
        if (!t_rear) { t_rear = tex2d(GL_RGBA8, 256, 256, GL_RGBA, GL_UNSIGNED_BYTE, 0, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT); }
        full(f_b, w, h, p_rear);
        bind(0, t_rear); glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 256, GL_RGBA, GL_UNSIGNED_BYTE, px);
        glUniform4f(uni(p_rear, "m"), (float)n->regs[0x56], (float)n->regs[0x57], ext3 * 2, 0);
        glDisable(GL_DEPTH_TEST); glDrawArrays(GL_TRIANGLES, 0, 3); glEnable(GL_DEPTH_TEST);
        glBindFramebuffer(GL_FRAMEBUFFER, f_a);
    }

    float light = m.light * 1.6f;                       /* the game darkens its colours at night: then the sun, or moon, casts less */
    float toon[96];
    for (int i = 0; i < 32; i++) { u32 c = rd16r(n->regs + 0x80 + 2 * i); toon[i * 3] = five(c); toon[i * 3 + 1] = five(c >> 5); toon[i * 3 + 2] = five(c >> 10); }
    glBindVertexArray(vao);
    Prog *scene = &scenes[own_depth];
    for (int k = own_depth ? 1 : 2; k >= 0; k -= 2) {       /* the ones this picture is drawn with */
        scene = &scenes[k]; glUseProgram(scene->p);
        put_m(scene, U_L, L); put_f(scene, U_BIAS, texel * 1.5f); put_f(scene, U_SMAP, 1.0f / SUN);
        glUniform3fv(scene->u[U_SUN], 1, sun); glUniform3fv(scene->u[U_SUNV], 1, sun); glUniform3fv(scene->u[U_ROLL], 1, m.roll);
        put_f(scene, U_SHADE, cast && !first ? S->strength * m.fade * (light > 1 ? 1 : light) : 0);
        glUniform3fv(scene->u[U_TOON], 32, toon);
        put_i(scene, U_HIGH, disp >> 1 & 1);
        put_f(scene, U_REF, disp & 4 ? five(n->regs[0x40]) + .001f : .012f);
        put_f(scene, U_NOISE, gl_noise);
        put_4(scene, U_FAR, un[2], un[3], ten(PM), wide); put_3(scene, U_RIM, rim[0], rim[1], rim[2]); put_3(scene, U_CON, 1.0f / (float)w, 1.0f / (float)h, 0); put_2(scene, U_PX, 0, 0);
        if (edges && once && !first) glUniform3fv(scene->u[U_ECOL], 8, ecol);
    }
    bind(1, t_sun); bind(2, once && !first ? t_ao2 : t_white); bind(3, once && !first ? t_sds : t_white); bind(4, once && !first ? t_small : t_white);
    glLineWidth((float)h / 192.0f);
#define NO_MARKS() do { if (marks) glDisable(GL_STENCIL_TEST); marks = 0; } while (0)
    for (u32 i = 0; i <= m.nrun; i++) {
        const MeshRun *q = &m.run[i];
        if (i == m.nrun || (q->late && !late)) {        /* the solid ones are in: shade them */
            NO_MARKS();
            if (first) {
                glDisable(GL_DEPTH_TEST); if (soft) small_shade(t_small, t_sds, un, (float)h / (float)w, ten(PM), wide); glEnable(GL_DEPTH_TEST);
                break;
            }
            if (M3 && asked && !(late && i == m.nrun)) {         /* one sample's normal and distance do for that, and for fog and outlines */
                glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_STENCIL_TEST); glColorMask(1, 1, 1, 1);
                one_sample(w, h);
                glEnable(GL_DEPTH_TEST);
            }
            if (late && i == m.nrun) break;
            if (soft && !once) {
                glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_STENCIL_TEST); glColorMask(1, 1, 1, 1);
                small_shade(t_attr, t_ds, un, (float)h / (float)w, ten(PM), wide);
                far_from(p_shade, un, (float)h / (float)w, ten(PM), wide);
                full(f_b, w, h, p_shade); bind(1, t_ao2);
                glUniform2f(uni(p_shade, "to"), rim[0], rim[1]); glUniform1f(uni(p_shade, "rim"), rim[2]);
                glEnable(GL_BLEND); glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR); glColorMask(1, 1, 1, 0); glDrawArrays(GL_TRIANGLES, 0, 3); glColorMask(1, 1, 1, 1); glDisable(GL_BLEND);
                glEnable(GL_DEPTH_TEST);
            }
            if (edges && !once) {
                glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_STENCIL_TEST); glDisable(GL_SCISSOR_TEST);
                full(f_b, w, h, p_edge); bind(1, t_attr); bind(2, t_ds);
                glUniform3fv(uni(p_edge, "ecol"), 8, ecol); glUniform2f(uni(p_edge, "dc"), wbuf && !own_depth ? P0[14] : 0, ten(P0)); glUniform2f(uni(p_edge, "px"), .5f / (ext3 * 2), .5f / 192);
                glDrawArrays(GL_TRIANGLES, 0, 3);
                glEnable(GL_DEPTH_TEST);
            }
            if (i == m.nrun) break;
            late = 1;
            if (stay) mask_one(1, 0, 0, 0, 0);
            else { glBindFramebuffer(GL_FRAMEBUFFER, f_b); glViewport(0, 0, w, h); glUseProgram(scene->p); glBindVertexArray(vao); bind(1, t_sun); bind(2, t_white); bind(3, t_white); bind(4, t_white); }
        }
        if (q->hidden || (first && q->seam == 1)) continue;
        if (cast && m.fade > .98f && (q->attr >> 4 & 3) == 3 && q->dark) continue;            /* the game's own, where the sun casts better ones */
        u32 alpha = q->attr >> 16 & 31, mode = q->attr >> 4 & 3, id = q->attr >> 24 & 63;
        int line = q->flat >> 1 & 1;
        /* nothing in it to see through: no alpha is asked for */
        int whole = !own_depth && !q->late && !line && mode != 3 && q->seam != 1 && alpha == 31 && (!q->tex || (q->tex->cutout && !q->tex->holes && !q->tex->lv[0])) && (!(disp & 4) || (n->regs[0x40] & 31) < 31);
        if (scene != &scenes[whole ? 2 : own_depth]) { scene = &scenes[whole ? 2 : own_depth]; glUseProgram(scene->p); }
        put_m(scene, U_P, m.proj[q->proj]);
        if (once) { const int now = !first && !late; put_3(scene, U_CON, 1.0f / (float)w, 1.0f / (float)h, now && soft); put_2(scene, U_PX, now && edges ? .5f / (ext3 * 2) : 0, now && edges ? .5f / 192 : 0); }
        /* the viewport on the wider picture */
        float x1 = (float)(q->viewport & 255), y1 = (float)(q->viewport >> 8 & 255), vw = (float)(q->viewport >> 16 & 255) - x1 + 1, vh = (float)(q->viewport >> 24) - y1 + 1;
        int part_view = vw < 255 || vh < 191;
        { float in[4] = {x1, y1, vw, vh}; if (part_view) exactly(m.proj[m.main_proj], m.proj[q->proj], in); put_4(scene, U_VP, in[2] / 2 / ext3, in[3] / 192, (in[0] + in[2] / 2 - 128) / ext3, (in[1] * 2 + in[3]) / 192 - 1); }
        if (part_view) {            /* one that ends at the screen's side (a room seen through a door that goes on there) goes on to the display's */
            const int from = x1 < 1 ? 0 : (int)((x1 - 128 + ext3) / ext3 / 2 * (float)tw), to = x1 + vw > 255 ? tw : (int)((x1 + vw - 128 + ext3) / ext3 / 2 * (float)tw);
            glEnable(GL_SCISSOR_TEST); glScissor(from, (int)(y1 / 192 * (float)th), to - from, (int)(vh / 192 * (float)th));
        }
        put_i(scene, U_MODE, (int)mode); put_f(scene, U_ALPHA, line && !alpha ? 1 : cast && mode == 3 && q->dark ? five(alpha) * (1 - m.fade) : five(alpha));
        put_i(scene, U_HASTEX, q->tex != 0); put_i(scene, U_CUTOUT, q->tex && q->tex->cutout);
        /* white light with nothing solid in it (the rays round a sun, a flash, sparks) is no surface that a shadow could fall on */
        int glow = q->late && q->tex && q->tex->white && !q->tex->cutout;
        put_i(scene, U_LIT, !q->flat && q->floor != 3 && !glow);
        put_f(scene, U_ID, (float)(id | (edges && (alpha == 31 || line) ? 64 : 0) | (q->attr >> 15 & 1) << 7));
        put_f(scene, U_GROUND, q->floor == 1);
        /* The map is too coarse for a head's shadow on itself, which would change with every breath: looked up from in front of the whole body. */
        put_f(scene, U_OWN, q->floor == 2 ? m.body : 0);
        use_texture(q->tex, q->wrap);
        put_4(scene, U_TSIZE, q->tex ? 1.0f / (float)q->tex->w : 0, q->tex ? 1.0f / (float)q->tex->h : 0, 0, 0);
        GLenum prim = line ? GL_LINES : GL_TRIANGLES;
        /* "equal" depth: a layer on a surface, shown where it is no further off than the DS lets pass; the surface keeps its depth */
        int on = (q->attr >> 14 & 1) || q->seam == 1;
        const float *PP = m.proj[q->proj]; int both = 0;
        if (on && PP[11] < 0) { glDepthFunc(GL_LEQUAL); glDepthMask(0); put_3(scene, U_PULL, .125f, ten(PP), PP[14]); }
        else { both = on; on = 0; put_3(scene, U_PULL, q->floor == 1 && PP[11] < 0 ? -.05f : 0, ten(PP), PP[14]); }
#define DRAW() glDrawElements(prim, (GLsizei)q->count, GL_UNSIGNED_INT, (const void *)(size_t)(q->first * 4))
        /* Without an eye, sheets lie one on another at depths told apart exactly: a wipe draws its colour only where the sheet before it was let through.
         * So it is "equal" to both sides here: the stencil's top bit notes where it is not in front of what is there by more than that. */
        both &= mode != 3;
        if (first) { put_i(scene, U_PART, 0); DRAW(); }
        else if (both) {
            NO_MARKS(); glEnable(GL_STENCIL_TEST); glStencilMask(0x80); glDepthMask(0); glColorMask(0, 0, 0, 0); put_i(scene, U_PART, 0);
            put_2(scene, U_ROOM, 1.0f / 16384, .125f); glDepthFunc(GL_GEQUAL);
            glStencilFunc(GL_ALWAYS, 0x80, 0x80); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE); DRAW();
            if (late) { glDepthFunc(GL_ALWAYS); glStencilFunc(GL_EQUAL, (GLint)(0x40 | id), 0x7F); glStencilOp(GL_KEEP, GL_KEEP, GL_ZERO); DRAW(); }
            glColorMask(1, 1, 1, 1); put_2(scene, U_ROOM, -1.0f / 16384, -.125f); glDepthFunc(GL_LEQUAL);
            glStencilMask(0x7F); glStencilFunc(GL_EQUAL, (GLint)(0x80 | (late ? 0x40 | id : 0)), 0x80); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
            if (late) { glEnable(GL_BLEND); if (disp & 8) glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); else glBlendFunc(GL_ONE, GL_ZERO); }
            DRAW();
            glDisable(GL_BLEND); put_2(scene, U_ROOM, 0, 0); glDisable(GL_SCISSOR_TEST);
            glStencilMask(0x80); glClearBufferiv(GL_STENCIL, 0, zero); if (part_view) glEnable(GL_SCISSOR_TEST);
            glDisable(GL_STENCIL_TEST); glDepthFunc(GL_LESS); glDepthMask(1);
        } else if (mode == 3) {                /* the DS's own shadows: a mask in the stencil's top bit, then the shadow outside it, once */
            NO_MARKS(); glEnable(GL_STENCIL_TEST); glDepthMask(0);
            put_i(scene, U_PART, 0);
            glStencilMask(0x80);
            if (!id) { glColorMask(0, 0, 0, 0); glStencilFunc(GL_ALWAYS, 0x80, 0x80); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE); DRAW(); glColorMask(1, 1, 1, 1); }
            else {
                glStencilFunc(GL_NOTEQUAL, 0x80, 0x80); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
                glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); DRAW(); glDisable(GL_BLEND);
                glDisable(GL_SCISSOR_TEST); glClearBufferiv(GL_STENCIL, 0, zero);
                if (part_view) glEnable(GL_SCISSOR_TEST);
            }
            glDisable(GL_STENCIL_TEST); glDepthMask(1);
        } else if (!late) {
            put_i(scene, U_PART, q->seam == 1 ? 3 : 0);
            if (q->seam == 1) {         /* only where that ground shows, not what lies on it */
                NO_MARKS(); glEnable(GL_STENCIL_TEST); glStencilMask(0x7F);
                if (mask_one) mask_one(1, 0, 0, 0, 0); else glBindFramebuffer(GL_FRAMEBUFFER, f_b);         /* only its colour: another target would begin a new pass */
                glStencilFunc(GL_EQUAL, 1, 0x7F); glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP); glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                DRAW();
                glDisable(GL_BLEND); if (mask_one) mask_one(1, 1, 1, 1, 1); else glBindFramebuffer(GL_FRAMEBUFFER, f_a);
                glDisable(GL_STENCIL_TEST);
            } else {
                const int want = q->seam == 2 ? 2 : 1;
                if (marks != want) { if (!marks) { glEnable(GL_STENCIL_TEST); glStencilMask(0x7F); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE); } glStencilFunc(GL_ALWAYS, want == 2, 0x7F); marks = want; }
                DRAW();
            }
        } else {
            deep |= !on && (alpha == 31 || (q->attr >> 11 & 1));
            if (alpha == 31) { put_i(scene, U_PART, 1); DRAW(); }           /* texels that hide what is behind them */
            put_i(scene, U_PART, 2);
            glEnable(GL_BLEND); glEnable(GL_STENCIL_TEST); glStencilMask(0x7F); glStencilFunc(GL_NOTEQUAL, (GLint)(0x40 | id), 0x7F); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
            if (disp & 8) glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); else glBlendFunc(GL_ONE, GL_ZERO);
            glDepthMask((GLboolean)(q->attr >> 11 & 1 && !on));
            DRAW();
            glDepthMask((GLboolean)!on); glDisable(GL_BLEND); glDisable(GL_STENCIL_TEST);
        }
        if (on) { glDepthFunc(GL_LESS); glDepthMask(1); }
        if (part_view) glDisable(GL_SCISSOR_TEST);
    }
    }
    if (stay && late) mask_one(1, 1, 1, 1, 1);
    glDisable(GL_DEPTH_TEST);
    const int left = !asked && (!late || stay) ? 2 : 1;           /* what nobody reads again: distances, and normals where they have not left the chip yet */
    if (M3 && fog) {
        if (stay) one_sample(w, h);
        else if (deep) blit(f_ms, fbo_a, w, h, GL_DEPTH_BUFFER_BIT);     /* fog goes by the water's own distance, not by what lies behind it */
        glBindFramebuffer(GL_FRAMEBUFFER, stay ? f_ms : f_msb);
    }
    if (M3) {                           /* the chip works in tiles: what nobody reads again it need not write out */
        static const GLenum ds[2] = {GL_DEPTH_STENCIL_ATTACHMENT, GL_COLOR_ATTACHMENT1}, all[3] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_DEPTH_STENCIL_ATTACHMENT};
        glInvalidateFramebuffer(GL_FRAMEBUFFER, left, ds);
        blit(f_ms, fbo_b, w, h, GL_COLOR_BUFFER_BIT);
        glInvalidateFramebuffer(GL_READ_FRAMEBUFFER, 3, all);
    } else if (!fog) { static const GLenum ds[2] = {GL_DEPTH_STENCIL_ATTACHMENT, GL_COLOR_ATTACHMENT1}; glInvalidateFramebuffer(GL_FRAMEBUFFER, left, ds); }       /* only fog reads it once more */
    if (!fog) return t_col;
    fresh(f_out, w, h, p_post);
    bind(0, t_col); bind(1, t_attr); bind(2, t_ds);
    float dens[32];
    for (int i = 0; i < 32; i++) { int v = n->regs[0x60 + i] & 127; dens[i] = v == 127 ? 1 : (float)v / 128; }
    u32 fc = rd32r(n->regs + 0x58);
    glUniform1i(uni(p_post, "fogalpha"), disp >> 6 & 1);
    glUniform1fv(uni(p_post, "dens"), 32, dens); glUniform4f(uni(p_post, "fcol"), five(fc), five(fc >> 5), five(fc >> 10), five(fc >> 16));
    glUniform1f(uni(p_post, "foff"), (float)(rd16r(n->regs + 0x5C) & 0x7FFF)); glUniform1f(uni(p_post, "fstep"), (float)(0x400 >> (disp >> 8 & 15)));
    glUniform2f(uni(p_post, "dc"), wbuf && !own_depth ? P0[14] : 0, ten(P0));
    glDrawArrays(GL_TRIANGLES, 0, 3);
    return t_out;
}

#undef m
/* ---- the two screens ---- */
static struct { int filled, grown; u32 l[192][4]; HdRec rec[192][256], beside[192][2 * SIDE]; } sent[2];       /* what the chip has: a status bar or a menu often stays as it is */
/* Puts the pieces of a HUD in, out columns further out than the DS has them: in one line, and in all. */
static void hud_row(const HdHud *U, int y, int out, HdRec rec[256], HdRec beside[2 * SIDE]) {
    for (int k = 0; k < 2; k++) for (int i = 0; i < HUD_WIDE; i++) {
        const HdRec *p = &U->px[y][k][i];
        const int x = k ? 256 - HUD_WIDE + i + out : i - out;
        if (!p->pos3d || x < -SIDE || x >= 256 + SIDE) continue;
        HdRec *t = x < 0 ? &beside[SIDE + x] : x > 255 ? &beside[SIDE + x - 256] : &rec[x];
        if (t->pos3d && t->id1 < 4 && U->over[y] >> t->id1 & 1) continue;         /* a box that has opened over it */
        const u8 solid = t->fl & HD_SOLID3D;
        if (p->pos3d > 1) *t = *p, t->pos3d = 3;
        else *t = (HdRec){p->c1, t->c1, p->id1, t->id1, (u8)(t->pos3d ? 3 : 1), p->fl};
        t->fl |= solid;
    }
}
void hdgl_hud(const HdHud *U, int e, int out, HdRec rec[192][256], HdRec beside[192][2 * SIDE]) { for (int y = 0; y < 192; y++) if (U->on[y] == e + 1) hud_row(U, y, out, rec[y], beside[y]); }
/* 1: not as they were, in the rows from `rows[0]` to before `rows[1]`, with those that show it as well */
static int notes(const HdSnap *n, int e, const HdSettings *S, HdRec beside[192][2 * SIDE], int out, int *rows) {
    static u32 l[192][4];
    const u32 ground = n->has3d && !(n->disp3dcnt & 0x4000) && (rd32r(n->regs + 0x50) >> 16 & 31);
    for (int y = 0; y < 192; y++) {
        const HdLine *H = &n->line[e][y];
        l[y][0] = H->bldcnt | (u32)H->hofs << 16; l[y][1] = (u32)(H->is3d && n->has3d) | (u32)(H->effect & 3) << 1 | (u32)H->eva << 8 | (u32)H->evb << 16 | (u32)H->ey << 24; l[y][2] = H->mb | (u32)H->mf << 8; l[y][3] = ground;
    }
    /* the lines that are not as the chip has them, from the first to the last */
    const int all = !sent[e].filled, lines = all || memcmp(sent[e].l, l, sizeof l);
    int from[2] = {192, 192}, to[2] = {-1, -1};
    for (int y = 0; y < 192; y++) {
        HdRec row[256], wing[2 * SIDE]; const HdRec *r = n->rec[e][y], *b = beside[y];
        if (n->hud && n->hud->on[y] == e + 1) { memcpy(row, r, sizeof row); memcpy(wing, b, sizeof wing); hud_row(n->hud, y, out, row, wing); r = row; b = wing; }
        if (all || memcmp(sent[e].rec[y], r, sizeof row)) { memcpy(sent[e].rec[y], r, sizeof row); if (y < from[0]) from[0] = y; to[0] = y; }
        if (all || memcmp(sent[e].beside[y], b, sizeof wing)) { memcpy(sent[e].beside[y], b, sizeof wing); if (y < from[1]) from[1] = y; to[1] = y; }
    }
    const int pixels = to[0] >= 0 || to[1] >= 0;
    rows[0] = from[0] < from[1] ? from[0] : from[1]; rows[1] = (to[0] > to[1] ? to[0] : to[1]) + 1;
    if (lines) for (int y = 0; y < 192; y++) if (all || memcmp(sent[e].l[y], l[y], sizeof l[y])) { if (y < rows[0]) rows[0] = y; if (y >= rows[1]) rows[1] = y + 1; }
    rows[0] = rows[0] > 3 ? rows[0] - 3 : 0; rows[1] = rows[1] < 189 ? rows[1] + 3 : 192;     /* rounding looks two rows off, and the soft step between pixels one more */
    if (lines) { memcpy(sent[e].l, l, sizeof l);
    bind(1, t_line[e]); glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 192, GL_RGBA_INTEGER, GL_UNSIGNED_INT, l); }
    if (pixels) bind(0, t_rec[e]);
    if (to[0] >= 0) glTexSubImage2D(GL_TEXTURE_2D, 0, SIDE, from[0], 256, to[0] - from[0] + 1, GL_RG_INTEGER, GL_UNSIGNED_INT, sent[e].rec[from[0]]);
    if (to[1] >= 0) { const HdRec *b = sent[e].beside[from[1]]; const int h = to[1] - from[1] + 1;
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 2 * SIDE);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, from[1], SIDE, h, GL_RG_INTEGER, GL_UNSIGNED_INT, b); glTexSubImage2D(GL_TEXTURE_2D, 0, SIDE + 256, from[1], SIDE, h, GL_RG_INTEGER, GL_UNSIGNED_INT, b + SIDE);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0); }
    sent[e].filled = 1;
    if (!S->smooth2d && (lines || pixels)) sent[e].grown = 0;
    if (!S->smooth2d || (sent[e].grown && !lines && !pixels)) return lines || pixels;
    if (!sent[e].grown) { rows[0] = 0; rows[1] = 192; }
    bind(0, t_rec[e]); bind(1, t_line[e]); sent[e].grown = 1;
    for (int k = 0; k < 2; k++) {
        const int by = 2 << k;
        if (rows[1] - rows[0] == 192) fresh(k ? f_i2[e] : f_i1[e], WIDE * by, 192 * by, p_grow);
        else { full(k ? f_i2[e] : f_i1[e], WIDE * by, 192 * by, p_grow); glEnable(GL_SCISSOR_TEST); glScissor(0, rows[0] * by, WIDE * by, (rows[1] - rows[0]) * by); }
        glUniform1i(uni(p_grow, "first"), !k); bind(2, k ? t_i1[e] : t_i2[e]); glDrawArrays(GL_TRIANGLES, 0, 3);
        glDisable(GL_SCISSOR_TEST);
    }
    return 1;
}
/* which engine a screen shows, and whether 3D is on it */
static int engine_of(const HdSnap *n, int screen, int *is3d) {
    int e = n->line[0][96].screen == screen ? 0 : 1, c = 0;
    for (int y = 0; y < 192; y++) c += n->line[e][y].is3d;
    *is3d = c > 96 && n->has3d;
    return e;
}
/* Whether a screen's 3D goes on at its sides: not where it does not reach the edge itself (a level drawn in 2D with figures in 3D, a small window). What
 * lies before it does not matter: a menu that opens must not change the picture round it. */
static struct { u32 at, since; int wide, known, now; } was[2];
/* A flat place put together from pieces, as a street seen from the side, ends beside the screen where its pieces do, often in stairs, with holes between. It is seen as far
 * as all of it goes, and ends there in one line: how many columns on each side, SIDE when it goes on or is no such place */
static void flat_end(const HdSnap *n, int out[2]) {
    static unsigned long long on[2][192]; memset(on, 0, sizeof on);
    out[0] = out[1] = SIDE;
    for (u32 i = 0; n->has3d && i < n->geo->npoly; i++) {
        const GeoPoly *p = &n->geo->poly[i]; const s32 *P = n->geo->proj[p->proj]; const HdTex *t = n->geo->tex[i];
        if (p->hidden || p->n != 4 || (p->attr >> 16 & 31) != 31) continue;
        if (abs(P[3]) + abs(P[7]) + abs(P[11]) > 2) return;             /* a view with depth ends as what is in it does */
        if (t && t->holes) continue;
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (int v = 0; v < 4; v++) {
            const GeoVtx *q = &n->geo->vtx[p->first + v]; const float w = q->w ? (float)q->w : 4096, x = (float)q->x / w * 128, y = 96 - (float)q->y / w * 96;
            x0 = fminf(x0, x); x1 = fmaxf(x1, x); y0 = fminf(y0, y); y1 = fmaxf(y1, y);
        }
        const int up = y0 < 0 ? 0 : (int)(y0 + .5f), down = y1 > 192 ? 192 : (int)(y1 + .5f);
        for (int k = 0; k < 2; k++) {               /* columns from -1, the screen's last, outwards */
            float a = (k ? x0 : -x1) - 127, b = (k ? x1 : -x0) - 127; int c0 = a < 0 ? 0 : (int)(a + .5f), c1 = b > SIDE + 1 ? SIDE + 1 : b < 0 ? 0 : (int)(b + .5f);
            if (c1 > c0 && c0 < 64) for (int y = up; y < down; y++) on[k][y] |= (c1 > 63 ? ~0ull : (1ull << c1) - 1) & ~((1ull << c0) - 1);
        }
    }
    for (int k = 0; k < 2; k++) {
        int least = SIDE, rows = 0, short_ = 0;
        for (int y = 0; y < 192; y++) if (on[k][y] & 1) { int c = 0; while (c < SIDE && on[k][y] >> (c + 1) & 1) c++; rows++; short_ += c < SIDE; if (c < least) least = c; }
        if (rows > 176 && short_ > 7) out[k] = least;
    }
}
void hdgl_learnt(Learnt *L) { for (int k = 0; k < 2; k++) { learnt_frame(L, &was[k].at); learnt_frame(L, &was[k].since); learnt(L, &was[k].wide, sizeof was[k].wide); learnt(L, &was[k].known, sizeof was[k].known); learnt(L, &was[k].now, sizeof was[k].now); } }
static int sides(const HdSnap *n, int e, int screen, int is3d, float ex) {
    if (was[screen].known && n->frame == was[screen].at) return was[screen].wide;
    int flat = 0;
    flat_end(n, side_ends[screen]);
    for (int y = 0; y < 192; y++) for (int k = 0; k < 2; k++) flat += !(n->rec[e][y][k ? 254 : 1].fl & HD_SOLID3D);
    /* ... or one drawn as polygons, without a view, over the 3D */
    static u8 sheet[2][192];
    static float wide_[192]; memset(wide_, 0, sizeof wide_);         /* how much of each line such polygons take: a pipe or a block that leaves the screen is no picture */
    memset(sheet, 0, sizeof sheet);
    for (u32 i = 0; n->has3d && i < n->geo->npoly; i++) {
        const GeoPoly *p = &n->geo->poly[i];
        const s32 *P = n->geo->proj[p->proj];
        const HdTex *t = n->geo->tex[i];
        if (p->hidden || p->wide || abs(P[3]) + abs(P[7]) + abs(P[11]) > 2 || (p->attr >> 16 & 31) < 3) continue;       /* a mask that nobody sees is no picture */
        float x0 = 9, x1 = -9, up = 999, down = -999;
        for (int v = 0; v < p->n; v++) {
            const GeoVtx *q = &n->geo->vtx[p->first + v]; const float w = q->w ? (float)q->w : 4096, x = (float)q->x / w, y = 96 - (float)q->y / w * 96;
            x0 = fminf(x0, x); x1 = fmaxf(x1, x); up = fminf(up, y); down = fmaxf(down, y);
        }
        x0 = fmaxf(x0, -1); x1 = fminf(x1, 1);
        for (int s = (int)fmaxf(up + .5f, 0); x1 > x0 && s < 192 && (float)s + .5f < down; s++) wide_[s] += x1 - x0;
        for (int k = 0; k < 2; k++) {
            const GeoVtx *far = 0, *next = 0;           /* its two corners nearest that edge */
            float a = -9, b = -9, x[4], y[4];
            for (int v = 0; v < p->n; v++) {
                const GeoVtx *q = &n->geo->vtx[p->first + v];
                float w = q->w ? (float)q->w : 4096;
                x[v] = (float)q->x / w * (k ? 1.f : -1.f); y[v] = 96 - (float)q->y / w * 96;
                if (x[v] > a) { b = a; next = far; a = x[v]; far = q; } else if (x[v] > b) { b = x[v]; next = q; }
            }
            if (a < .985f || b < .985f || !next) continue;
            float y0 = y[far - &n->geo->vtx[p->first]], y1 = y[next - &n->geo->vtx[p->first]];
            for (int s = 0; s < 192; s++) {
                float f = ((float)s + .5f - y0) / (y1 - y0 + (y1 == y0));
                if (f < 0 || f > 1) continue;
                if (t && t->holes) {            /* is there anything of the picture? a few texels in from the edge */
                    float cs = 0, ct = 0;
                    for (int v = 0; v < p->n; v++) { cs += (float)n->geo->vtx[p->first + v].s / p->n; ct += (float)n->geo->vtx[p->first + v].t / p->n; }
                    float u = (float)far->s + f * (float)(next->s - far->s), v = (float)far->t + f * (float)(next->t - far->t), l = sqrtf((cs - u) * (cs - u) + (ct - v) * (ct - v)) + 1;
                    u = (u + (cs - u) / l * 24) / 16; v = (v + (ct - v) / l * 24) / 16;
                    int iu = (int)u, iv = (int)v;
                    if (iu < 0 || iv < 0 || (u32)iu >= t->w || (u32)iv >= t->h || !(t->raw[(u32)iv * t->w + (u32)iu] >> 24)) continue;
                }
                sheet[k][s] = 1;
            }
        }
    }
    for (int s = 0; s < 192; s++) if (wide_[s] < .75f) sheet[0][s] = sheet[1][s] = 0;
    if (n->has3d) { static u8 on[2][192]; scene_covers(n->geo, ex, on); for (int k = 0; k < 2; k++) for (int s = 0; s < 192; s++) if (on[k][s]) sheet[k][s] = 0; }
    memcpy(side_sheet[screen], sheet, sizeof sheet);
    int drawn = 0;
    for (int s = 0; s < 192; s++) drawn += sheet[0][s] + sheet[1][s];
    /* ... nor where its shapes end just there, at both edges: one that was drawn for the DS's screen alone. That a wall or a room ends near it says nothing:
     * someone who walks about sees that at every other step. in: lines with something just inside the edge, ends: and nothing beyond it.
     * place: a view in perspective that fills a part of the screen worth the name. What is beside a room there is what the game shows beside it */
    static u8 row[2][2][192];
    memset(row, 0, sizeof row);
    int place = 0; float left = 9, right = -9;
    for (u32 i = 0; n->has3d && i < n->geo->npoly; i++) {
        const GeoPoly *p = &n->geo->poly[i];
        if (p->hidden || p->n < 3 || (p->attr >> 16 & 31) < 3) continue;
        const s32 *P = n->geo->proj[p->proj];
        if (abs(P[3]) + abs(P[7]) + abs(P[11]) > 2) {
            place++;
            for (int v = 0; v < p->n; v++) {
                const GeoVtx *a = &n->geo->vtx[p->first + v];
                if (a->w <= 0) continue;
                float x = (float)a->x / (float)a->w;
                left = fminf(left, x); right = fmaxf(right, x);
            }
        }
        /* on which side of each of the four columns its corners are: few shapes have some on both */
        u32 any = 0, every = 15;
        for (int v = 0; v < p->n; v++) {
            const GeoVtx *a = &n->geo->vtx[p->first + v]; u32 is = 0;
            for (int c = 0; c < 4; c++) is |= (u32)((float)a->x - (c & 2 ? 1.f : -1.f) * (c & 1 ? 1.016f : .984f) * (float)a->w < 0) << c;
            any |= is; every &= is;
        }
        if (any != every) for (int k = 0; k < 2; k++) for (int o = 0; o < 2; o++) if ((any ^ every) >> (k * 2 + o) & 1) {
            const float at = (k ? 1.f : -1.f) * (o ? 1.016f : .984f);
            float y0 = 1e9f, y1 = -1e9f;
            for (int v = 0; v < p->n; v++) {            /* where the shape crosses that column, before it is divided by w */
                const GeoVtx *a = &n->geo->vtx[p->first + v], *b = &n->geo->vtx[p->first + (v + 1) % p->n];
                float da = (float)a->x - at * (float)a->w, db = (float)b->x - at * (float)b->w;
                if ((da < 0) == (db < 0)) continue;
                float f = da / (da - db), w = (float)a->w + f * (float)(b->w - a->w), y = (float)a->y + f * (float)(b->y - a->y);
                if (w <= 1) continue;
                y = 96 - y / w * 96;
                y0 = fminf(y0, y); y1 = fmaxf(y1, y);
            }
            int a = y0 < 0 ? 0 : (int)(y0 + .5f), b = y1 > 192 ? 192 : (int)(y1 + .5f);
            if (y0 < 1e8f && b > a) memset(row[o][k] + a, 1, (size_t)(b - a));
        }
    }
    int in[2] = {0, 0}, ends[2] = {0, 0};
    for (int k = 0; k < 2; k++) for (int y = 0; y < 192; y++) { in[k] += row[0][k][y]; ends[k] += row[0][k][y] && !row[1][k][y]; }
    place = place >= 24 && right - left > 1.f;
    int cut = in[0] > 8 && in[1] > 8 && ends[0] * 2 > in[0] && ends[1] * 2 > in[1];
    int now = is3d && (place || flat < (was[screen].wide ? 192 : 134)) && drawn < (was[screen].wide ? 322 : 264) && !cut;
    was[screen].now = now;
    hd_three_why[screen] = (u8)(!is3d | (!place && flat >= 134) << 1 | (drawn >= 264) << 2 | cut << 3);
    u32 gone = n->frame - was[screen].at;
    if (!was[screen].known || gone > 20) { was[screen].wide = now; was[screen].since = n->frame; }
    else if (now == was[screen].wide) was[screen].since = n->frame;
    else if (n->frame - was[screen].since >= 4) { was[screen].wide = now; was[screen].since = n->frame; }
    was[screen].known = 1; was[screen].at = n->frame;
    return was[screen].wide;
}
/* Half the picture's width in DS pixels: as wide as the screen, always, so that nothing changes its shape while playing. */
static float width_of(const HdSettings *S, int w, int h) {
    float x = 96.0f * (float)w / (float)h;
    return S->wide && x > 129 ? (x > 220 ? 220 : x) : 128;
}

/* The size 3D is drawn at. Its shape is the picture's own, so what is wider than the DS's screen is more of the scene. */
static void room(const HdSettings *S, float ex, int w, int h, int *W, int *H) {
    static const float more[5] = {1, .7f, 1, 1.5f, 2};
    float s = (float)w / (ex * 2) < (float)h / 192 ? (float)w / (ex * 2) : (float)h / 192;
    s *= S->percent ? (float)S->percent / 100 : more[S->scale < 1 || S->scale > 4 ? 2 : S->scale];
    if (s > 2160 / 192.0f) s = 2160 / 192.0f;
    if (s < 1) s = 1;
    *W = (int)(ex * 2 * s) & ~3; *H = (int)(192 * s) & ~3;
}

/* A game that makes 20 or 30 scenes a second shows each for some frames, and one drawn ahead is there when its frame comes. */
static struct { u32 list; int view, w, h; float ex; u16 disp; u8 regs[0x100]; HdSettings set; HdTex *tex[GEO_POLYS]; u32 npoly; } have;
static u32 layers;                      /* how many scenes were drawn */
static GLuint t_three; static int three_on;      /* the screen it was for */
int hdgl_layer(HdSnap *n, const HdSettings *S, int screen, int w, int h, int ahead) {
    int W, H, view = screen == 1;
    float ex = width_of(S, w, h);
    (void)ahead;
    room(S, ex, w, h, &W, &H);
    if (n->list && t_three && have.list == n->list && have.view == view && have.w == W && have.h == H && have.ex == ex && have.disp == n->disp3dcnt && have.npoly == n->geo->npoly &&
        !memcmp(&have.set, S, sizeof *S) && !memcmp(have.regs, n->regs, sizeof have.regs) && !memcmp(have.tex, n->geo->tex, n->geo->npoly * sizeof *have.tex)) return 0;
    if (!current()) return -1;
    clock_read(); clock_in();
    glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_STENCIL_TEST); glDisable(GL_SCISSOR_TEST);
    ext3 = ex;
    t_three = draw3d(n, S, W, H); layers++;
    clock_out();
    glFlush();
    GLenum e = glGetError();
    have.list = 0; three_on = screen;
    if (e || !t_three) { static int told; if (told++ < 5) fprintf(stderr, "hd: OpenGL error %x in a scene of %d by %d\n", e, W, H); return -1; }
    have.list = n->list; have.view = view; have.w = W; have.h = H; have.ex = ex; have.disp = n->disp3dcnt; have.set = *S; have.npoly = n->geo->npoly;
    memcpy(have.regs, n->regs, sizeof have.regs); memcpy(have.tex, n->geo->tex, n->geo->npoly * sizeof *have.tex);
    return 1;
}

/* A new place comes with dozens of new textures, and all of them made in the picture that first shows them is a jolt. Where pictures follow the display
 * a scene is known some of them earlier: each of those makes a part. */
void hdgl_textures(HdTex *const *list, u32 n, const HdSettings *S, int pictures) {
    static u32 round; round++;
    u32 todo = 0, made = 0; const int filter = S->textures;
#define MISSING(t) ((t) && ((t)->built != filter + 1 || !(t)->gl || (t)->gl_built != filter + 1))
#define ROOM(t) ((t)->w * (t)->h << 2 * hd_tex_grow(t, filter))
    for (u32 i = 0; i < n; i++) if (MISSING(list[i]) && list[i]->counted != round) { list[i]->counted = round; todo += ROOM(list[i]); }
    if (!todo || !current()) return;
    const u32 share = todo / (u32)(pictures < 1 ? 1 : pictures);
    clock_read(); clock_in();
    for (u32 i = 0; i < n && made <= share; i++) if (MISSING(list[i])) { made += ROOM(list[i]); hd_tex_custom(&list[i], 1, filter); make_texture(list[i], filter); }
    clock_out(); glFlush();
}

/* ---- a screen, 2D and 3D together ---- */
static struct { GLuint t, f; int w, h, there, e; u32 layer, at, mid, made; float stretch, ex; int soft2, three, copy, had; HdRec beside[192][2 * SIDE]; } pic[2];
float hdgl_across(int i) { return pic[i & 1].ex > 128 ? 1 + (pic[i & 1].ex / 128 - 1) * pic[i & 1].stretch : 1; }
static int hud_out[2], scene_wide = 1;          /* scene_wide: the 3D had something at its sides when it was last alone on a screen */
int hdgl_hud_out(int i) { return hud_out[i & 1]; }
u32 hdgl_made(int i) { return pic[i & 1].made; }
HdPicture hdgl_picture(int i) { return (HdPicture){pic[i & 1].t, pic[i & 1].w, pic[i & 1].h}; }
/* The wide picture that the game took a copy of, before the light of the whole screen, which often is all white or black then: where that copy is shown as a bitmap, this is shown instead. */
static struct { GLuint t, f; int w, h, there; float ex; u32 frame; } kept;
static void keep(const HdSnap *n, int e, int screen, float ex, int pw, int ph, GLuint t3) {
    int bad = 0, all = 1;
    if (e || ex <= 128 || !t3 || !n->line[0][96].taken || hd_side_to[screen] > 0 || pic[screen].copy || (kept.there && n->frame - kept.frame < 20)) return;        /* a game that takes one all the time is none that wants this */
    for (int y = 0; y < 192; y++) all &= n->line[0][y].taken != 0;
    if (!all) return;
    if (kept.w != pw || kept.h != ph) {
        if (kept.t) glDeleteTextures(1, &kept.t);
        kept.t = tex2d(GL_RGBA8, pw, ph, GL_RGBA, GL_UNSIGNED_BYTE, 0, GL_LINEAR); kept.f = target(kept.f, kept.t, 0, 0, 0, &bad); kept.w = pw; kept.h = ph; kept.there = 0;
        if (bad) { kept.w = 0; return; }
    }
    fresh(kept.f, pw, ph, p_screen);
    bind(0, t_rec[e]); bind(1, t_line[e]); bind(2, t_i2[e]); bind(3, t3);
    glUniform1i(uni(p_screen, "has3"), n->line[0][96].taken == 2 ? 7 : 3); glUniform1i(uni(p_screen, "kept"), 9);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    side_took(n); kept.there = 1; kept.ex = ex; kept.frame = n->frame;
}
int hdgl_screen(const HdSnap *n, const HdSettings *S, int screen, int w, int h) {
    int is3d, e = engine_of(n, screen, &is3d), any = 0, bad = 0;
    for (int y = 0; y < 192; y++) any |= n->line[e][y].is3d && n->line[e][y].screen == screen;
    GLuint t3 = any && n->has3d ? t_three : 0;
    float ex = width_of(S, w, h), k = (float)w / (ex * 2) < (float)h / 192 ? (float)w / (ex * 2) : (float)h / 192;
    int pw = (int)(ex * 2 * k + .5f), ph = (int)(192 * k + .5f);
    if (pw < 1 || ph < 1 || !current()) return 0;
    if (pw > w) pw = w;
    if (ph > h) ph = h;
    clock_read(); clock_in();
    if (!began) began = now_ns();
    glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_STENCIL_TEST); glDisable(GL_SCISSOR_TEST); glColorMask(1, 1, 1, 1);
    if (pic[screen].w != pw || pic[screen].h != ph) {
        if (pic[screen].t) glDeleteTextures(1, &pic[screen].t);
        pic[screen].t = tex2d(GL_RGBA8, pw, ph, GL_RGBA, GL_UNSIGNED_BYTE, 0, GL_LINEAR);
        pic[screen].f = target(pic[screen].f, pic[screen].t, 0, 0, 0, &bad);
        pic[screen].w = pw; pic[screen].h = ph; pic[screen].there = 0;
    }
    if (ex <= 128) { if (pic[screen].ex > 128) memset(pic[screen].beside, 0, sizeof pic[screen].beside); pic[screen].stretch = 0; pic[screen].copy = 0; }
    else if (!pic[screen].there || pic[screen].at != n->frame || pic[screen].mid != n->mid || pic[screen].ex != ex) {
        if (n->split) {         /* for as long as it slides the scene goes on at its sides as it did, and the page has none; nothing is learnt from it */
            for (int y = 0; y < 192; y++) for (int x = 0; x < 2 * SIDE; x++) pic[screen].beside[y][x] = (HdRec){0, 0, 5, 5, n->line[e][y].is3d && t3 && scene_wide ? 0 : 3, 0};
            pic[screen].copy = 0;
        } else {
            int three = sides(n, e, screen, is3d && t3, ex);
            pic[screen].copy = kept.there && kept.w == pw && kept.h == ph && kept.ex == ex ? side_copy(n, e) : side_copy(0, e);
            side_read(n, e, screen, three | was[screen].now << 1, pic[screen].beside);
            if (is3d && t3) scene_wide = hd_side_to[screen] < .5f;
        }
        pic[screen].stretch = 0; pic[screen].at = n->frame; pic[screen].mid = n->mid;         /* the picture keeps its shape, always */
    }
    /* stretched, its edges are the display's already */
    hud_out[screen] = ex > 128 && !side_home[screen] ? (int)((ex - 128 < SIDE ? ex - 128 : SIDE) * (1 - pic[screen].stretch)) : 0;
    int rows[2], news = notes(n, e, S, pic[screen].beside, hud_out[screen], rows);
    /* a screen where nothing has changed keeps its picture */
    if (!news && pic[screen].copy == pic[screen].had && (e || !n->line[0][96].taken) && pic[screen].there && pic[screen].e == e && pic[screen].layer == (t3 ? layers : 0) && pic[screen].ex == ex && pic[screen].soft2 == S->smooth2d && pic[screen].three == (t3 != 0)) { clock_out(); return 1; }
    /* without 3D it is drawn anew only where it has changed: a pointer on a map, a line of text */
    const int part = !t3 && !pic[screen].three && !pic[screen].copy && !pic[screen].had && pic[screen].there && pic[screen].e == e && pic[screen].ex == ex && pic[screen].soft2 == S->smooth2d && rows[1] - rows[0] < 192;
    static u32 made; pic[screen].made = ++made;
    pic[screen].there = 1; pic[screen].had = pic[screen].copy; pic[screen].e = e; pic[screen].layer = t3 ? layers : 0; pic[screen].ex = ex; pic[screen].soft2 = S->smooth2d; pic[screen].three = t3 != 0;
    float down = (float)ph / 192;
    if (part) { const int y0 = (int)((float)rows[0] * down), y1 = (int)ceilf((float)rows[1] * down); full(pic[screen].f, pw, ph, p_screen); glEnable(GL_SCISSOR_TEST); glScissor(0, y0, pw, (y1 < ph ? y1 : ph) - y0); }
    else fresh(pic[screen].f, pw, ph, p_screen);
    bind(0, t_rec[e]); bind(1, t_line[e]); bind(2, t_i2[e]); bind(3, t3 ? t3 : t_white);
    glUniform4f(uni(p_screen, "v"), (float)pw / 2, (float)ph / 2, down, down * (1 + (ex / 128 - 1) * pic[screen].stretch)); glUniform2f(uni(p_screen, "ext"), ex, ext3 > 0 ? ext3 : 128);
    glUniform1i(uni(p_screen, "smooth2"), S->smooth2d); glUniform1i(uni(p_screen, "has3"), t3 != 0);
    glUniform1i(uni(p_screen, "kept"), pic[screen].copy ? pic[screen].copy : 9); bind(4, pic[screen].copy ? kept.t : t_white);
    {   /* it may lie another way than it was taken: larger, as a view that goes in at a door, or in coarse pieces */
        const HdSide *D = &n->beside[e][96]; const int c = pic[screen].copy, mos = c && D->cnt[c] & 0x40; const s32 *A = D->lies[c > 2];
        glUniform2f(uni(p_screen, "grain"), mos ? D->grain[0] : 1, mos ? D->grain[1] : 1);
        if (c) { glUniform4f(uni(p_screen, "lies"), (float)A[0] / 256, (float)A[1] / 256, (float)A[2] / 256, (float)A[3] / 256); glUniform2f(uni(p_screen, "to"), (float)A[4] / 256, (float)A[5] / 256); }
    }
    glDrawArrays(GL_TRIANGLES, 0, 3); glDisable(GL_SCISSOR_TEST);
    keep(n, e, screen, ex, pw, ph, t3);
    clock_out();
    glFlush();
    GLenum er = glGetError();
    if (er || bad) { static int told; if (told++ < 5) fprintf(stderr, "hd: OpenGL error %x in a screen of %d by %d\n", er, pw, ph); return 0; }
    return 1;
}
