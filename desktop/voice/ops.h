#pragma once
#include <algorithm>
#include <utility>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include "cpu.h"
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>
#include <omp.h>

using std::string;
using std::to_string;
using Vec = std::vector<float>;

struct Matrix {
    int n, c;
    Vec data;
    Matrix(int rows, int cols) : n(rows), c(cols), data(size_t(rows)*cols) {}
    float* operator[](int i) { return data.data() + size_t(i)*c; }
    const float* operator[](int i) const { return data.data() + size_t(i)*c; }
    void add(const Matrix& other) {
        if (other.c != c || (other.n != 1 && other.n != n)) throw std::runtime_error("add shape");
        for(int i=0;i<n;i++) {
            const auto* row=other[other.n==1 ? 0 : i];
            for(int j=0;j<c;j++) (*this)[i][j]+=row[j];
        }
    }
};

#include "q4.h"
struct Entry { long long offset; int out, in, kernel, format; };
#include "lora.h"
struct Weights {
    Role role;
    std::map<string,Entry> index;
    std::ifstream file{"model.bin",std::ios::binary};
    std::vector<unsigned short> tile;
    int depth=22,blocks=0;
    std::vector<unsigned char> codes;
    Weights() : tile(4096*1024) {
        std::ifstream table("index.txt");
        Entry e;
        string name;
        table>>name;
        if(name=="EXPET_Q4V1") {
            if(!(table>>depth>>blocks)||depth<1||depth>22||blocks<1||blocks>8) throw std::runtime_error("bad depth");
            while(table>>name>>e.offset>>e.out>>e.in>>e.kernel>>e.format) index[name]=e;
        } else {
            table.clear(); table.seekg(0); e.format=0;
            while(table>>name>>e.offset>>e.out>>e.in>>e.kernel) index[name]=e;
        }
        if (!file || !index.count("style")) throw std::runtime_error("invalid weight files");
        file.exceptions(std::ios::failbit | std::ios::badbit);
    }
    void read(long long pos, void *ptr, size_t bytes) {
        file.seekg(pos);
        file.read(static_cast<char*>(ptr),bytes);
    }
    void packed(long long offset,size_t n) {
        if(n%64||n>tile.size()) throw std::runtime_error("invalid Q4 size");
        codes.resize(n/64*34);read(offset,codes.data(),codes.size());
        unpack(codes.data(),tile.data(),n);
    }
    void expand(long long offset,float* dst,size_t n) {
        packed(offset,n);
        const float* lut=half_table();
        for(size_t i=0;i<n;i++) dst[i]=lut[tile[i]];
    }
    Vec get(const string& name) {
        auto e=index.at(name);
        if(e.kernel) throw std::runtime_error("packed "+name);
        Vec data(e.in*e.out);
        if(e.format==4) expand(e.offset,data.data(),data.size());
        else read(e.offset,data.data(),data.size()*4);
        return data;
    }
    Matrix row(const string& name,int id=0) {
        auto e=index.at(name);
        if (id<0 || id>=e.out) throw std::runtime_error("embedding id");
        Matrix result(1,e.in);
        if(e.format==4) expand(e.offset+id*e.in/64*34,result[0],e.in);
        else read(e.offset+id*e.in*4,result[0],e.in*4);
        return result;
    }
};

VOICE_AVX512 inline float dot512(const float* a,const float* b,int n) {
    __m512 sum=_mm512_setzero_ps();
    for(int i=0;i<n;i+=16)
        sum=_mm512_fmadd_ps(_mm512_loadu_ps(a+i),_mm512_loadu_ps(b+i),sum);
    return _mm512_reduce_add_ps(sum);
}

// Give each row a compile-time index to keep accumulators in registers.
template<class F, size_t... I>
__forceinline void each_row(F fn, std::index_sequence<I...>) {
    (fn(std::integral_constant<size_t,I>{}), ...);
}

// MSVC baseline x64 allocates 16 vector registers. Use 12 for accumulated sums.
// Accumulation stays in float, with no im2col materialization.
template<int Width>
VOICE_AVX512 inline void kernel512(const Matrix& x, Matrix& y, const unsigned short* w, const float* bias,
                   int start,int col,int taps,int dilation,int pad) {
    constexpr int Rows=Width==32 ? 6 : 12;
    __m512 lo[Rows],hi[Rows];
    each_row([&](auto r) {
        lo[r]=_mm512_loadu_ps(bias);
        if constexpr(Width==32) hi[r]=_mm512_loadu_ps(bias+16);
    },std::make_index_sequence<Rows>{});
    for(int k=0;k<taps;k++) {
        const int pos=start+dilation*k-pad;
        const float* rows[Rows];
        static const float zeros[4096]={};
        for(int r=0;r<Rows;r++) rows[r]=unsigned(pos+r)<unsigned(x.n) ? x[pos+r] : zeros;
        for(int i=0;i<x.c;i++,w+=Width) {
            auto a=_mm512_cvtph_ps(_mm256_loadu_si256((const __m256i*)w));
            __m512 b;
            if constexpr(Width==32) b=_mm512_cvtph_ps(_mm256_loadu_si256((const __m256i*)(w+16)));
            each_row([&](auto r) {
                auto v=_mm512_set1_ps(rows[r][i]);
                lo[r]=_mm512_fmadd_ps(v,a,lo[r]);
                if constexpr(Width==32) hi[r]=_mm512_fmadd_ps(v,b,hi[r]);
            },std::make_index_sequence<Rows>{});
        }
    }
    each_row([&](auto r) {
        if (start+int(r)<y.n) {
            _mm512_storeu_ps(y[start+r]+col,lo[r]);
            if constexpr(Width==32) _mm512_storeu_ps(y[start+r]+col+16,hi[r]);
        }
    },std::make_index_sequence<Rows>{});
}

VOICE_AVX2 inline float dot256(const float *a,const float *b,int n) {
    auto sum=_mm256_setzero_ps();
    for (int i=0;i<n;i+=8)
        sum=_mm256_fmadd_ps(_mm256_loadu_ps(a+i),_mm256_loadu_ps(b+i),sum);
    auto s=_mm_add_ps(_mm256_castps256_ps128(sum),_mm256_extractf128_ps(sum,1));
    s=_mm_add_ps(s,_mm_movehl_ps(s,s));
    return _mm_cvtss_f32(_mm_add_ss(s,_mm_shuffle_ps(s,s,1)));
}

inline float dot(const float *a,const float *b,int n) {
    if(active_isa==Isa::AVX512) return dot512(a,b,n);
    if(active_isa==Isa::AVX2) return dot256(a,b,n);
    float result=0;
    for(int i=0;i<n;i++) result+=a[i]*b[i];
    return result;
}

// AVX2 has 16 vector registers. Work on six time steps and 16 channels per pass.
template<int Width>
VOICE_AVX2 inline void kernel256(const Matrix& x, Matrix& y, const unsigned short* weights,
                               const float* bias,int start,int col,int taps,int dilation,int pad) {
    static const float zeros[4096]={};
    constexpr int Rows=6;
    for(int offset=0;offset<Width;offset+=16) {
        for(int t=start;t<start+12 && t<y.n;t+=Rows) {
            auto w=weights;
            __m256 lo[Rows],hi[Rows];
            each_row([&](auto r) {
                lo[r]=_mm256_loadu_ps(bias+offset);
                hi[r]=_mm256_loadu_ps(bias+offset+8);
            },std::make_index_sequence<Rows>{});
            for(int k=0;k<taps;k++) {
                int p=t+k*dilation-pad;
                const float *rows[Rows];
                for(int r=0;r<Rows;r++) rows[r]=unsigned(p+r)<unsigned(x.n)?x[p+r]:zeros;
                for(int i=0;i<x.c;i++,w+=Width) {
                    auto a=_mm256_cvtph_ps(_mm_loadu_si128((const __m128i*)(w+offset)));
                    auto b=_mm256_cvtph_ps(_mm_loadu_si128((const __m128i*)(w+offset+8)));
                    each_row([&](auto r) {
                        auto v=_mm256_set1_ps(rows[r][i]);
                        lo[r]=_mm256_fmadd_ps(v,a,lo[r]);
                        hi[r]=_mm256_fmadd_ps(v,b,hi[r]);
                    },std::make_index_sequence<Rows>{});
                }
            }
            each_row([&](auto r) {
                if(t+int(r)<y.n) {
                    _mm256_storeu_ps(y[t+r]+col+offset,lo[r]);
                    _mm256_storeu_ps(y[t+r]+col+offset+8,hi[r]);
                }
            },std::make_index_sequence<Rows>{});
        }
    }
}

// Every binary16 bit pattern maps to a binary32 value. The fallback needs no F16C.
inline const float *half_table() {
    static const auto table=[] {
        std::vector<float> values(65536);
        for(unsigned h=0;h<65536;h++) {
            unsigned exp=(h>>10)&31, fraction=h&1023;
            if(!exp) values[h]=(h&0x8000?-1.f:1.f)*fraction*0x1p-24f;
            else {
                unsigned bits=((h&0x8000)<<16)|((exp==31?255:exp+112)<<23)|(fraction<<13);
                std::memcpy(&values[h],&bits,4);
            }
        }
        return values;
    }();
    return table.data();
}

template<int Width>
inline void kernel(const Matrix& x, Matrix& y, const unsigned short* w, const float* bias,
                   int start,int col,int taps,int dilation,int pad) {
    if(active_isa==Isa::AVX512) {
        kernel512<Width>(x,y,w,bias,start,col,taps,dilation,pad);
        if constexpr(Width==32)
            if(start+6<y.n)kernel512<Width>(x,y,w,bias,start+6,col,taps,dilation,pad);
        return;
    }
    if(active_isa==Isa::AVX2) return kernel256<Width>(x,y,w,bias,start,col,taps,dilation,pad);
    const float *lut=half_table();
    int rows=std::min(12,y.n-start);
    float accum[12][Width];
    for(int r=0;r<rows;r++) std::copy_n(bias,Width,accum[r]);
    for(int k=0;k<taps;k++) {
        int p=start+k*dilation-pad;
        int begin=std::max(0,-p),end=std::min(rows,x.n-p);
        for(int i=0;i<x.c;i++,w+=Width) {
            float weights[Width];
            for(int j=0;j<Width;j++) weights[j]=lut[w[j]];
            for(int r=begin;r<end;r++) {
                float v=x[p+r][i];
                for(int j=0;j<Width;j++) accum[r][j]+=v*weights[j];
            }
        }
    }
    for(int r=0;r<rows;r++) std::copy_n(accum[r],Width,y[start+r]+col);
}

struct Network : Weights {
    // Keep the original call boundary: with /fp:fast, inlining the small wrapper
    // changes floating-point contraction in callers and can shift PCM by one LSB.
    __declspec(noinline) Matrix conv(const Matrix& x,const string& name,int dilation=1,int stride=1) {
        Matrix y(0,0);
        convInto(x,y,name,dilation,stride);
        return y;
    }

    // A separate destination allows the decoder to reuse its large frame buffers.
    void convInto(const Matrix& x,Matrix& y,const string& name,int dilation=1,int stride=1) {
        auto e=index.at(name+".weight");
        auto bias=blocks && name=="enc_p.style_proj"?role.style:get(name+".bias");
        if (&x==&y || e.in!=x.c || e.out!=int(bias.size())*stride) throw std::runtime_error("shape "+name);
        int extra=stride>1 && e.kernel>0 && e.kernel%2==0;
        y.n=x.n+extra;
        y.c=e.out;
        y.data.resize(size_t(y.n)*y.c);
        if(!e.kernel) {
            auto weight=get(name+".weight");
            if(x.c%16) throw std::runtime_error("width "+name);
            for(int i=0;i<x.n;i++) for(int j=0;j<e.out;j++)
                y[i][j]=dot(x[i],weight.data()+j*x.c,x.c)+bias[j];
            return;
        }
        size_t count=size_t(e.out)*e.in*e.kernel;
        if (count>tile.size() || x.c>4096) throw std::runtime_error("weight tile "+name);
        if(e.format==4) packed(e.offset,count);
        else read(e.offset,tile.data(),count*2);
        int padding=(e.kernel/2)*dilation;
        int width=std::min(32,e.out);
        if (int(bias.size()) < width) {
            auto phase=bias;
            bias.insert(bias.end(),phase.begin(),phase.end());
        }
        int blocks=e.out/width;
        int groups=(y.n+11)/12;
        #pragma omp parallel for schedule(static) if(count*x.n>200000)
        for(int b=0;b<blocks*groups;b++) {
            int col=(b/groups)*width;
            int start=(b%groups)*12;
            auto weights=tile.data()+col*e.in*e.kernel;
            auto base=bias.data()+col%bias.size();
            if(width==32) kernel<32>(x,y,weights,base,start,col,e.kernel,dilation,padding);
            else kernel<16>(x,y,weights,base,start,col,e.kernel,dilation,padding);
        }
        // Apply B(Ax) without allocating or merging dense weights.
        auto it=role.layers.find(name);
        if(it!=role.layers.end()){
            if(stride!=1) throw std::runtime_error("Invalid role stride");
            const auto &p=it->second;
            int r=role.rank;
            for(int t=0;t<x.n;t++){
                float h[16]={};
                for(int j=0;j<r;j++)for(int k=0;k<e.kernel;k++){
                    int pos=t+k*dilation-padding;
                    if(pos>=0 && pos<x.n)h[j]+=dot(x[pos],p.a.data()+(j*e.kernel+k)*e.in,e.in);
                }
                for(int ch=0;ch<e.out;ch++)
                    for(int j=0;j<r;j++)y[t][ch]+=h[j]*p.b[ch*r+j];
            }
        }
        if(stride>1) {
            y.n=x.n*stride;
            y.c=e.out/stride;
            if(extra) std::memmove(y[0],y[0]+e.out/2,size_t(y.n)*y.c*4);
            y.data.resize(size_t(y.n)*y.c);
        }
    }

    void norm(Matrix& x,const string& key,bool bert=false) {
        auto scale=get(key+(bert?".weight":".gamma"));
        auto shift=get(key+(bert?".bias":".beta"));
        if(int(scale.size())!=x.c) throw std::runtime_error("norm "+key);
        for(int i=0;i<x.n;i++) {
            float* a=x[i];
            double mean=0, var=0;
            for(int j=0;j<x.c;j++) mean+=a[j];
            mean/=x.c;
            for(int j=0;j<x.c;j++) var+=(a[j]-mean)*(a[j]-mean);
            float inv=1/std::sqrt(var/x.c+(bert && key.find("adapter.")!=0?1e-7:1e-5));
            for(int j=0;j<x.c;j++) a[j]=(a[j]-float(mean))*inv*scale[j]+shift[j];
        }
    }
};

inline void gelu(Matrix& x) {
    #pragma omp parallel for if(x.n*x.c>40000)
    for(int i=0;i<x.n;i++) for(int j=0;j<x.c;j++) {
        float v=x[i][j];
        x[i][j]=0.5f*v*(1+std::erf(v*0.70710678f));
    }
}

inline void softmax(float* x,int n) {
    float peak=*std::max_element(x,x+n),sum=0;
    for(int i=0;i<n;i++) sum+=(x[i]=std::exp(x[i]-peak));
    for(int i=0;i<n;i++) x[i]/=sum;
}
