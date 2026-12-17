#pragma once
// Each 34 byte group encodes 64 values and one positive binary16 scale.
inline const float *half_table();
VOICE_AVX2 inline void unpack_fast(const unsigned char *src,unsigned short *dst,size_t count) {
    const auto mask=_mm_set1_epi8(15);
    for(size_t n=0;n<count;n+=64,src+=34) {
        unsigned short bits;
        memcpy(&bits,src,2);
        const auto scale=_mm256_cvtph_ps(_mm_set1_epi16(bits));
        for(int k=0;k<4;k++) {
            const auto packed=_mm_loadl_epi64((const __m128i*)(src+2+k*8));
            auto codes=_mm_sub_epi8(_mm_and_si128(mask,_mm_unpacklo_epi8(packed,_mm_srli_epi16(packed,4))),_mm_set1_epi8(8));
            for(int r=0;r<2;r++) {
                auto y=_mm256_mul_ps(scale,_mm256_cvtepi32_ps(_mm256_cvtepi8_epi32(codes)));
                _mm_storeu_si128((__m128i*)(dst+n+k*16+r*8),_mm256_cvtps_ph(y,0));
                codes=_mm_srli_si128(codes,8);
            }
        }
    }
}
inline void unpack(const unsigned char *src,unsigned short *dst,size_t count) {
    if(active_isa!=Isa::SSE2) return unpack_fast(src,dst,count);
    // Positive half scales multiplied by a signed integer, nearest even rounding.
    for(size_t n=0;n<count;n+=64,src+=34) {
        unsigned short s;
        memcpy(&s,src,2);
        int exp=s>>10,base=(s&1023)+(exp?1024:0);
        for(int j=0;j<64;j++) {
            int q=((src[2+j/2]>>(4*(j%2)))&15)-8;
            if(!q) { dst[n+j]=0; continue; }
            int v=std::abs(q)*base,b=0;
            while((v>>b)>=2048) ++b;
            int h=b?(v+(1<<(b-1))-1+((v>>b)&1))>>b:v;
            dst[n+j]=(q<0?32768:0)+1024*(std::max(1,exp)-1+b)+h;
        }
    }
}
