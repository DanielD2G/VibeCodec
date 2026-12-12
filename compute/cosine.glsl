// Orthonormal DCT-II, round(64 * (k ? sqrt(2) : 1) * cos(pi*(j+0.5)*k/16)).
// Integer transforms keep the RTX and mobile references bit-exact.
#ifdef INVERSE
const ivec4 matrix[64]=ivec4[](
    ivec4(64,90,89,87),ivec4(84,80,75,70),ivec4(64,57,50,43),ivec4(35,26,18,9),
    ivec4(64,87,75,57),ivec4(35,9,-18,-43),ivec4(-64,-80,-89,-90),ivec4(-84,-70,-50,-26),
    ivec4(64,80,50,9),ivec4(-35,-70,-89,-87),ivec4(-64,-26,18,57),ivec4(84,90,75,43),
    ivec4(64,70,18,-43),ivec4(-84,-87,-50,9),ivec4(64,90,75,26),ivec4(-35,-80,-89,-57),
    ivec4(64,57,-18,-80),ivec4(-84,-26,50,90),ivec4(64,-9,-75,-87),ivec4(-35,43,89,70),
    ivec4(64,43,-50,-90),ivec4(-35,57,89,26),ivec4(-64,-87,-18,70),ivec4(84,9,-75,-80),
    ivec4(64,26,-75,-70),ivec4(35,90,18,-80),ivec4(-64,43,89,9),ivec4(-84,-57,50,87),
    ivec4(64,9,-89,-26),ivec4(84,43,-75,-57),ivec4(64,70,-50,-80),ivec4(35,87,-18,-90),
    ivec4(64,-9,-89,26),ivec4(84,-43,-75,57),ivec4(64,-70,-50,80),ivec4(35,-87,-18,90),
    ivec4(64,-26,-75,70),ivec4(35,-90,18,80),ivec4(-64,-43,89,-9),ivec4(-84,57,50,-87),
    ivec4(64,-43,-50,90),ivec4(-35,-57,89,-26),ivec4(-64,87,-18,-70),ivec4(84,-9,-75,80),
    ivec4(64,-57,-18,80),ivec4(-84,26,50,-90),ivec4(64,9,-75,87),ivec4(-35,-43,89,-70),
    ivec4(64,-70,18,43),ivec4(-84,87,-50,-9),ivec4(64,-90,75,-26),ivec4(-35,80,-89,57),
    ivec4(64,-80,50,-9),ivec4(-35,70,-89,87),ivec4(-64,26,18,-57),ivec4(84,-90,75,-43),
    ivec4(64,-87,75,-57),ivec4(35,-9,-18,43),ivec4(-64,80,-89,90),ivec4(-84,70,-50,26),
    ivec4(64,-90,89,-87),ivec4(84,-80,75,-70),ivec4(64,-57,50,-43),ivec4(35,-26,18,-9));
#else
const ivec4 matrix[64]=ivec4[](
    ivec4(64,64,64,64),ivec4(64,64,64,64),ivec4(64,64,64,64),ivec4(64,64,64,64),
    ivec4(90,87,80,70),ivec4(57,43,26,9),ivec4(-9,-26,-43,-57),ivec4(-70,-80,-87,-90),
    ivec4(89,75,50,18),ivec4(-18,-50,-75,-89),ivec4(-89,-75,-50,-18),ivec4(18,50,75,89),
    ivec4(87,57,9,-43),ivec4(-80,-90,-70,-26),ivec4(26,70,90,80),ivec4(43,-9,-57,-87),
    ivec4(84,35,-35,-84),ivec4(-84,-35,35,84),ivec4(84,35,-35,-84),ivec4(-84,-35,35,84),
    ivec4(80,9,-70,-87),ivec4(-26,57,90,43),ivec4(-43,-90,-57,26),ivec4(87,70,-9,-80),
    ivec4(75,-18,-89,-50),ivec4(50,89,18,-75),ivec4(-75,18,89,50),ivec4(-50,-89,-18,75),
    ivec4(70,-43,-87,9),ivec4(90,26,-80,-57),ivec4(57,80,-26,-90),ivec4(-9,87,43,-70),
    ivec4(64,-64,-64,64),ivec4(64,-64,-64,64),ivec4(64,-64,-64,64),ivec4(64,-64,-64,64),
    ivec4(57,-80,-26,90),ivec4(-9,-87,43,70),ivec4(-70,-43,87,9),ivec4(-90,26,80,-57),
    ivec4(50,-89,18,75),ivec4(-75,-18,89,-50),ivec4(-50,89,-18,-75),ivec4(75,18,-89,50),
    ivec4(43,-90,57,26),ivec4(-87,70,9,-80),ivec4(80,-9,-70,87),ivec4(-26,-57,90,-43),
    ivec4(35,-84,84,-35),ivec4(-35,84,-84,35),ivec4(35,-84,84,-35),ivec4(-35,84,-84,35),
    ivec4(26,-70,90,-80),ivec4(43,9,-57,87),ivec4(-87,57,-9,-43),ivec4(80,-90,70,-26),
    ivec4(18,-50,75,-89),ivec4(89,-75,50,-18),ivec4(-18,50,-75,89),ivec4(-89,75,-50,18),
    ivec4(9,-26,43,-57),ivec4(70,-80,87,-90),ivec4(90,-87,80,-70),ivec4(57,-43,26,-9));
#endif
const int DQ[16]=int[](0,8,11,16,23,33,47,67,96,137,196,280,400,572,817,1167);
shared int rows[1536];
void coords(int lane,out int addr,out int stride,out bool valid){
    int k=lane/16;
    ivec2 xy=origin();
    if(k<4)xy+=16*ivec2(k%2,k/2);
    else xy/=2;
    xy.y+=lane%16;
    valid=xy.y<(k<4?H:H/2);
    stride=k<4?W/4:W/8;
    addr=(k<4?0:(W*H+CHROMA_PAD)/4+(k-4)*(W*H/16))+xy.y*stride+xy.x/4;
}
int sum4(ivec4 p){return p.x+p.y+p.z+p.w;}
void cosine(inout ivec4 a[4],int lane){
    int base=(lane/16)*256;
    int row=lane%16;
#ifdef INVERSE
    // Output rows j and 15-j differ only in the sign of odd frequencies.
    [[unroll]] for(int j=0;j<8;j++){
        ivec4 x=matrix[4*j]*a[0]+matrix[4*j+1]*a[1]+matrix[4*j+2]*a[2]+matrix[4*j+3]*a[3];
        int even=x.x+x.z+8,odd=x.y+x.w;
        rows[base+16*j+row]=(even+odd)>>4;
        rows[base+16*(15-j)+row]=(even-odd)>>4;
    }
    barrier();
    ivec4 b[4];
    [[unroll]] for(int j=0;j<4;j++)[[unroll]] for(int i=0;i<4;i++)b[j][i]=rows[lane*16+j*4+i];
    [[unroll]] for(int j=0;j<8;j++){
        ivec4 x=matrix[4*j]*b[0]+matrix[4*j+1]*b[1]+matrix[4*j+2]*b[2]+matrix[4*j+3]*b[3];
        int even=x.x+x.z+2048,odd=x.y+x.w;
        a[j/4][j%4]=(even+odd)>>12;
        a[3-j/4][3-j%4]=(even-odd)>>12;
    }
#else
    for(int j=0;j<16;j++){
        ivec4 x=matrix[4*j]*a[0]+matrix[4*j+1]*a[1]+matrix[4*j+2]*a[2]+matrix[4*j+3]*a[3];
        rows[base+16*j+row]=(sum4(x)+8)>>4;
    }
    barrier();
    ivec4 b[4];
    for(int j=0;j<4;j++)for(int i=0;i<4;i++)b[j][i]=rows[lane*16+j*4+i];
    for(int j=0;j<16;j++){
        ivec4 x=matrix[4*j]*b[0]+matrix[4*j+1]*b[1]+matrix[4*j+2]*b[2]+matrix[4*j+3]*b[3];
        a[j/4][j%4]=(sum4(x)+2048)>>12;
    }
#endif
}
