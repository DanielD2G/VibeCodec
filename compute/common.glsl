// In a standalone receiver leave a gap for interleaved UV after luma.
// The reference planes then follow the output NV12 in the same allocation.
layout(constant_id=0) const int CHROMA_PAD=0;
layout(set=0,binding=0,std430) readonly buffer Input { uint src[]; };
layout(set=0,binding=1,std430) readonly buffer Reference { uint ref[]; };
layout(set=0,binding=2,std430) writeonly buffer Output { uint dst[]; };
layout(set=0,binding=3,std430) buffer Bitstream { uint packet[]; };
layout(set=0,binding=4,std430) buffer Scratch { uint tmp[]; };
layout(constant_id=3) const uint TILES=5700u;
const uint TABLE=4u, BODY=TABLE+2u*TILES;
layout(constant_id=4) const uint WORDS=28500u;
layout(constant_id=5) const uint FLEX=0u;
const uint INTRA=TABLE+3u*TILES;
const uint HIST=64u+TILES*384u;
const uint BINS=FLEX!=0u?64u:16u;
// Keep two extra bits of magnitude for ranking only. These never travel on
// the wire. Prefer the larger errors even when both quantize to one symbol.
uint priorityOf(uint token){
    uint level=token&15u;
    return FLEX==0u||level==0u ? level : (level<<2)|((token>>5)&3u);
}
layout(constant_id=1) const int W=3040;
layout(constant_id=2) const int H=1904;
const int COLS=W/32, ROWS=(H+31)/32;
const int Q[16]=int[](0, 7, 11, 16, 23, 34, 50, 74, 109, 161, 238, 352, 520, 768, 1135, 1678);
uint tile() { return gl_WorkGroupID.x; }
ivec2 origin() { return ivec2(tile()%uint(COLS),tile()/uint(COLS))*32; }
int wrapAt(int a,int n){return (a+n)%n;}
int getRef(ivec2 xy, int w, int h, int base) {
    int i=base + wrapAt(xy.y,h)*w + wrapAt(xy.x,w);
    return int((ref[i>>2]>>((i&3)*8)) & 255u);
}
ivec4 pixels(uint v) {return ivec4((uvec4(v) >> uvec4(0,8,16,24)) & 255u);}
uint bytes(ivec4 p) {
    uvec4 u=uvec4(clamp(p,0,255));
    return u.x | (u.y<<8) | (u.z<<16) | (u.w<<24);
}
ivec4 row4(ivec2 p, int w, int h, int base) {
    int x=wrapAt(p.x,w);
    int r=base+wrapAt(p.y,h)*w;
    int a=(r+x)>>2;
    uint first=ref[a];
    int shift=8*(x&3);
    if(shift==0) return pixels(first);
    return pixels((first>>shift) | (ref[(x+4>=w)?r>>2:a+1]<<(32-shift)));
}
ivec4 linearPredict(ivec2 p,ivec2 mv,int w,int h,int base){
    ivec2 coord=p+(mv>>3), f=mv&7;
    ivec4 a=row4(coord,w,h,base);
    if((f.x|f.y)==0) return a;
    ivec4 b=row4(coord+ivec2(1,0),w,h,base);
    ivec4 c=row4(coord+ivec2(0,1),w,h,base);
    ivec4 d=row4(coord+ivec2(1,1),w,h,base);
    return (((8-f.x)*a+f.x*b)*(8-f.y) + ((8-f.x)*c+f.x*d)*f.y+32)>>6;
}
// Symmetric 4-tap cubic phase filter. Integer weights sum to 64.
const ivec4 weights[8]=ivec4[](
    ivec4(0,64,0,0),ivec4(-5,62,8,-1),ivec4(-7,56,17,-2),ivec4(-8,48,27,-3),
    ivec4(-6,38,38,-6),ivec4(-3,27,48,-8),ivec4(-2,17,56,-7),ivec4(-1,8,62,-5));
ivec4 horizontal(ivec2 p,ivec4 f,int w,int h,int base){
    ivec4 a=row4(p-ivec2(1,0),w,h,base);
    ivec4 b=row4(p+ivec2(3,0),w,h,base);
    return f.x*a+f.y*ivec4(a.yzw,b.x)+f.z*ivec4(a.zw,b.xy)+f.w*ivec4(a.w,b.xyz);
}
ivec4 interp(ivec2 p,ivec2 mv,int w,int h,int base){
    ivec2 coord=p+(mv>>3), f=mv&7;
    if((f.x|f.y)==0)return row4(coord,w,h,base);
    ivec4 fx=weights[f.x], fy=weights[f.y];
    ivec4 v=ivec4(0);
    for(int i=0;i<4;i++)v+=fy[i]*horizontal(coord+ivec2(0,i-1),fx,w,h,base);
    return clamp((v+2048)>>12,0,255);
}
ivec2 motion(uint t){
    uint m=packet[TABLE+2u*t];
    return ivec2(int(m<<16)>>16,int(m)>>16);
}
void block(int lane,out ivec2 p,out int w,out int h,out int base,out ivec2 mv) {
    bool y=lane<64;
    int n=y?8:4;
    p=origin()/(y?1:2)+4*ivec2(lane%n,(lane%(n*n))/n);
    w=y?W:W/2;
    h=y?H:H/2;
    base=y?0:(W*H+CHROMA_PAD+(lane>=80?W*H/4:0));
    mv=motion(tile());
    if(!y)mv=(mv+1)>>1;
}
ivec4 hadamard(ivec4 v) {
    ivec4 a=v.xxzz+ivec4(1,-1,1,-1)*v.yyww;
    return a.xyxy+ivec4(1,1,-1,-1)*a.zwzw;
}
void transform(inout ivec4 a, inout ivec4 b, inout ivec4 c, inout ivec4 d) {
    ivec4 ab=a+b, cd=c+d, ba=a-b, dc=c-d;
    a=hadamard(ab+cd);
    b=hadamard(ba+dc);
    c=hadamard(ab-cd);
    d=hadamard(ba-dc);
}
