/** @file start_shaders.inc
 * @brief 移植自 Loom v83 的 wl-preview-assets-overview-liquid.js。色散使用会话选定的档位，去掉未启用的品牌贴图。
 */
constexpr char vertexSource[] = R"glsl(
out vec2 vUv;
void main(){
 vec2 p=vec2(float((gl_VertexID << 1)&2),float(gl_VertexID&2));
 vUv=p;gl_Position=vec4(2.*p-1.,0.,1.);
}
)glsl";

constexpr char fieldSource[] = R"glsl(
in vec2 vUv;out vec4 outColor;
uniform vec2 uPhase,uFoldCenter;
uniform sampler2D uGuide;
uniform float uIdle;
uniform float uSwirl,uScale,uSheen;
uint hash4(ivec4 x) {
 uvec4 k=uvec4(x)*uvec4(1597334677u,3812015801u,958689733u,2798796415u);
 uint h=k.x^k.y^k.z^k.w;h^=h>>16;h*=2246822519u;h^=h>>13;h*=3266489917u;return h^(h>>16);
}
float vertex4(ivec4 i,vec4 x){
 float t=max(.60-dot(x,x),0.);
 uint h=hash4(i);vec4 g=vec4(float(h&1u),float((h>>1)&1u),float((h>>2)&1u),float((h>>3)&1u))*2.-1.;
 // 按 Loom Liquid 1.1 的做法用掩码选择分量，避免驱动丢失动态下标写入。
 uint skip=(h>>4)&3u;
 g*=vec4(notEqual(uvec4(skip),uvec4(0u,1u,2u,3u)));
 t*=t;return t*t*dot(g,x);
}
// 四维单纯形采样，沿相位圆推进时间。
float simplex4(vec4 p){
 const float F=.3090169944,G=.1381966011;
 vec4 i=floor(p+dot(p,vec4(F))), x=p-i+dot(i,vec4(G));
 // 六次固定比较。坐标相等时排在后面的轴获胜，与 CPU 采样次序一致。
 vec3 xyz=vec3(greaterThan(x.xxx,x.yzw));
 vec2 yz=vec2(greaterThan(x.yy,x.zw));
 float zw=float(x.z>x.w);
 vec4 r=vec4(xyz.x+xyz.y+xyz.z, 1.-xyz.x+yz.x+yz.y,
             2.-xyz.y-yz.x+zw, 3.-xyz.z-yz.y-zw);
 vec4 a=step(vec4(3.),r), b=step(vec4(2.),r), c=step(vec4(1.),r);
 ivec4 j=ivec4(i);
 return 30.*(vertex4(j,x)+vertex4(j+ivec4(a),x-a+G)+vertex4(j+ivec4(b),x-b+2.*G)
   +vertex4(j+ivec4(c),x-c+3.*G)+vertex4(j+ivec4(1),x-1.+4.*G));
}
float n(vec2 p,float shift){return simplex4(vec4(p,uPhase*.53+vec2(shift,shift*1.23)));}
float island(vec2 q, vec2 center, vec2 width, float a){
 vec2 b=q-center;
 vec2 e=vec2(cos(a),sin(a));
 vec2 v=vec2(dot(e,b),dot(vec2(-e.y,e.x),b))/width;
 return exp(-dot(v,v));
}
void main(){
 vec2 screen=(vUv-.5)*2.;

 vec2 p=screen+(screen-uFoldCenter)*(.94*uIdle);
 float c=uPhase.x,s=uPhase.y;
 float d=1.12+uScale*1.18;
 vec2 q=p*d;
 vec2 flow=vec2(n(q,2.1),n(q+vec2(2.,-1.3),6.2));
 vec2 w=p+(.17+.50*uSwirl)*flow;
 vec2 curl=vec2(n(w*d*.82+vec2(-1.4,.6),3.2),n(w*d*.96+vec2(.8,3.1),5.7));
 w+=(.09+.24*uSwirl)*curl;

 float a=island(w,vec2(-.42+.29*c,.40+.25*s),vec2(.48,.29),.66+1.1*s);
 float b=island(w,vec2(.46+.23*s,.24-.30*c),vec2(.37,.52),-.75+.72*c);
 float k=island(w,vec2(-.34+.33*s,-.57+.22*c),vec2(.54,.28),-.46-1.05*s);
 float e=island(w,vec2(.54-.33*c,-.56-.16*s),vec2(.33,.23),.9+s);
 float relief=n(w*(1.55+uScale*.9),.21);
 float fold=n(w*(2.8+uScale*.86)+vec2(.52,-.3),4.47);
 a*=.71+.29*c;b*=.75+.23*s;k*=.71-.26*c;e*=.56-.33*s;
 float body=1.-(1.-a)*(1.-b)*(1.-k)*(1.-e);
 float dark=island(w,vec2(-.11+.21*s,.03-.13*c),vec2(.51,.33),-1.+.55*s);
 float volume=max(0.,body*(1.-.67*dark)+(.19*relief+.08*fold)*sqrt(body));
 if(uIdle>.0001){

  vec2 drift=screen+.079*(w-p)+vec2(.022*relief,.0265*fold);
  float guide=texture(uGuide,drift*.5+.5).a;
  float ripples=.80+.39*smoothstep(-.27,.27,.77*relief+.51*fold);
  float wake=guide*ripples;
  float carried=volume*(1.-.91*smoothstep(.10,.96,uIdle));
  float gathered=.98*wake*smoothstep(.02,.88,uIdle);
  volume=carried+gathered;
 }
 float sheen=(.65+.47*relief+.25*fold);
 float base=.015+.64*pow(volume,1.42);
 float white=(.14+.56*uSheen)*pow(volume,2.7)*sheen;
 outColor=vec4(clamp(base+white,0.,1.),.5+.5*flow,1.);

}
)glsl";

constexpr char dotSource[] = R"glsl(
in vec2 vUv;out vec4 outColor;
uniform highp sampler2D uField;
uniform bool uCellPass;
uniform vec2 uCellOrigin;
uniform vec2 uCss;
uniform float uArtHeight,uCenterY,uSpreadX;
uniform float uOpen;
uniform float uDensity,uRotation,uDot,uFeather,uCorner,uVignette;
uniform float uChromatic;
uniform bool uDark;
uniform float uWeave;
float wave(vec2 p){return texture(uField,p*.5+.5).r;}
float rounded(vec2 p,vec2 halfSize,float radius){
 vec2 q=abs(p)-halfSize+radius;return min(max(q.x,q.y),0.)+length(max(q,0.))-radius;
}
vec3 dispersion(vec2 sampleP,vec3 values,float origin){
 if(uChromatic<=0.)return vec3(origin);
 vec2 flow=values.gb*2.-1.;
 vec2 grad=vec2(wave(sampleP+vec2(.033,0.))-wave(sampleP-vec2(.033,0.)),
                wave(sampleP+vec2(0.,.033))-wave(sampleP-vec2(0.,.033)));
 float edgeColor=smoothstep(.008,.11,length(grad))*(1.-.80*smoothstep(.56,.92,origin));

 vec2 split=uChromatic*edgeColor*(vec2(.092,-.074)+.126*flow);
 vec3 bands=vec3(wave(sampleP+split)*.96,wave(sampleP+split*.06),wave(sampleP-split*1.20)*1.04);
 bands=mix(vec3(origin),bands,smoothstep(0.,.24,uChromatic)*(.51+.35*edgeColor));
 return bands;
}
// 只沿窗口横轴展开。先回到屏幕坐标缩放，再转回流场坐标。
vec2 samplePoint(vec2 cell,mat2 rot){
 vec2 p=transpose(rot)*(cell/(.5*uDensity));
 p.x/=uSpreadX;
 return rot*p;
}
void main(){
 float a=radians(uRotation);
 mat2 rot=mat2(cos(a),sin(a),-sin(a),cos(a));
 if(uCellPass){
  // 网格包围框旋转后有大片角落在视口外。多留一格，保留跨边缘的圆点和羽化。
  vec2 p=transpose(rot)*((gl_FragCoord.xy-uCellOrigin)/(.5*uDensity));
  vec2 mid=vec2(0.,2.*uCenterY-uCss.y)/uArtHeight;
  float guard=2./uDensity;
  outColor=vec4(0.);
  if(any(greaterThan(abs(p-mid),uCss/uArtHeight+guard)))return;
  p.x/=uSpreadX;
  if(uWeave==0. && any(greaterThan(abs(p),vec2(1.04,.84)+(.012+guard))))return;
  vec2 sampleP=rot*p;
  vec3 values=texture(uField,sampleP*.5+.5).rgb;
  // 亮度不超过 .018 时，最大透明度 .925 * smoothstep(.014,.19,.018) 不足半个量化级。
  if(values.r>.018)outColor=vec4(dispersion(sampleP,values,values.r),values.r);
  return;
 }
 float artHeight=uArtHeight;
 float aspect=uCss.x/artHeight;
 vec2 mid=vec2(uCss.x*.5,uCenterY);
 // 第一个读回的扫描行直接对应 Qt 图像的顶边。
 vec2 coords=vUv*uCss;
 vec2 p=(vec2(coords.x-mid.x,mid.y-coords.y))*2./artHeight;
 // 以逻辑像素确定圆点间距，fwidth 根据物理像素计算抗锯齿。
 vec2 grid=(rot*p)*(.5*uDensity);
 vec2 cell=floor(grid)+.5,within=grid-cell,sampleP=samplePoint(cell,rot);
 float d=length(within),aa=max(.018,length(fwidth(grid)));
 // 每个圆点只有流场样本和色散是常量。边缘、点径和抗锯齿仍按原始像素计算。
 bool cached=uCellOrigin.x>0.;
 vec4 values=cached ? texelFetch(uField,ivec2(floor(grid)+uCellOrigin),0)
                    : texture(uField,sampleP*.5+.5);
 float origin=cached ? values.a : values.r;
 if(origin<=.014){outColor=vec4(0.);return;}
 float release=smoothstep(.05,1.,uOpen);
 vec2 frame=vec2(min(.86*aspect,1.04),.84);
 vec2 local=vec2(p.x/uSpreadX,p.y);
 float edge=1.-smoothstep(-uFeather,.012,rounded(local,frame,uCorner));
 if(uVignette>0.)edge*=1.-uVignette*.84*smoothstep(.22,1.01,length(local/frame)*.707);
 float inBetween=4.*uWeave*(1.-uWeave);
 float baseAlpha=min(.925,.89*release+.15*inBetween)*edge*smoothstep(.014,.19,origin);
 float idleGlow=uWeave*.78*smoothstep(.055,.53,origin);
 float alpha=baseAlpha+(1.-baseAlpha)*idleGlow;
 // 低于半个量化级的预乘颜色和透明度均为零，跳过色散采样。
 if(alpha<.00195){outColor=vec4(0.);return;}
 vec3 bands=cached ? values.rgb : dispersion(sampleP,values.rgb,origin);
 float radius=uDot*clamp(.12+pow(origin,.68)*1.06,.10,1.);

 float dotMask=1.-smoothstep(radius-aa*.5,radius+aa*.5,d);
 vec3 pixel=vec3(.010,.012,.018)+.033*bands+pow(max(bands,0.),vec3(.93))*dotMask*1.46;
 vec3 reflectRGB=clamp(vec3(.025,.027,.031)+pixel,0.,1.);
 vec3 ink=uDark ? reflectRGB : 1.-reflectRGB;
 // Qt 小端 ARGB32 的内存顺序为 BGRA，省去界面合成时的通道转换。
 outColor=vec4(ink.bgr*alpha,alpha);
}
)glsl";
