// One 32-bit directory entry for each 32 x 32 luma + 2 x 16 x 16 chroma tile.
// A solid tile stores all three values inline. Otherwise the upper 16 bits
// locate the chroma endpoints, 96 mode pairs and the compact index data.
const uint PAL=TABLE+TILES;
const uint CAP=42200u;
void coordinates(int lane,out int addr,out int stride,out int plane,out bool valid) {
    bool y=lane<64;
    int n=y?8:4;
    ivec2 p=origin()/(y?1:2)+4*ivec2(lane%n,(lane%(n*n))/n);
    plane=y?0:(lane<80?1:2);
    stride=y?W/4:W/8;
    valid=p.y<(y?H:H/2);
    addr=(y?0:((W*H+CHROMA_PAD)/4+(plane-1)*W*H/16))+p.y*stride+p.x/4;
}
// Count all halfwords before a given 4 x 4 block. Each mode is two bits.
// 00 = low, 01 = high, 10 = binary, 11 = four levels.
uint halfCount(uint bits){
    uint high=bits&0xaaaaaaaau;
    return uint(bitCount(high)+bitCount(high&(bits<<1)));
}
uint priorWords(uint lane,uint bits){
    return halfCount(bits&((1u<<(2u*(lane%16u)))-1u));
}
ivec4 rowDecode(uint codes,ivec4 levels) {
    uvec4 k=(uvec4(codes)>>uvec4(0,2,4,6))&3u;
    return ivec4(levels[k.x],levels[k.y],levels[k.z],levels[k.w]);
}
