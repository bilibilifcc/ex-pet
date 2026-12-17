#pragma once
#include <cstring>
#include "ops.h"

struct Utterance {
    std::vector<int> ids,counts,phone,tone;
    explicit Utterance(std::istream& stream) {
        int tokens,phones;
        if(!(stream>>tokens>>phones) || tokens<2 || tokens>512 || phones<3 || phones>1200)
            throw std::runtime_error("invalid input length");
        ids.resize(tokens);
        counts.resize(tokens);
        phone.resize(phones);
        tone.resize(phones);
        for(auto* row:{&ids,&counts,&phone,&tone})
            for(int& id:*row) if(!(stream>>id) || id<0) throw std::runtime_error("invalid input");
        int total=0;
        for(int n:counts) {
            if(n>phones) throw std::runtime_error("phone count");
            total+=n;
        }
        if(total!=phones) throw std::runtime_error("phone alignment");
    }
};

inline int bucket(int delta) {
    int d=std::abs(delta);
    if(d<=128) return 256+delta;
    int distance=128+std::ceil(std::log(d/128.)/std::log(511./128)*127);
    return std::clamp(256+(delta<0?-distance:distance),0,511);
}

VOICE_AVX512 inline void add512(float* dest,const float* value,const float* relative,float score,int width) {
    for(int d=0;d<width;d+=16) {
        auto a=_mm512_loadu_ps(value+d);
        if(relative) a=_mm512_add_ps(a,_mm512_loadu_ps(relative+d));
        _mm512_storeu_ps(dest+d,_mm512_fmadd_ps(a,_mm512_set1_ps(score),_mm512_loadu_ps(dest+d)));
    }
}
VOICE_AVX2 inline void add256(float* dest,const float* value,const float* relative,float score,int width) {
    for(int d=0;d<width;d+=8) {
        auto a=_mm256_loadu_ps(value+d);
        if(relative) a=_mm256_add_ps(a,_mm256_loadu_ps(relative+d));
        _mm256_storeu_ps(dest+d,_mm256_fmadd_ps(a,_mm256_set1_ps(score),_mm256_loadu_ps(dest+d)));
    }
}
inline void accumulate(float* dest,const float* value,const float* relative,float score,int width) {
    if(active_isa==Isa::AVX512) return add512(dest,value,relative,score,width);
    if(active_isa==Isa::AVX2) return add256(dest,value,relative,score,width);
    for(int d=0;d<width;d++) dest[d]+=(value[d]+(relative?relative[d]:0.f))*score;
}

struct Encoder : Network {
    Matrix attention(const Matrix& x,const string& name,bool bert) {
        int n=x.n, width=bert?64:96;
        string prefix=name+(bert?".self.":".conv_");
        auto q=conv(x,prefix+(bert?"query_proj":"q"));
        auto k=conv(x,prefix+(bert?"key_proj":"k"));
        auto v=conv(x,prefix+(bert?"value_proj":"v"));
        auto relk=get(bert?prefix+"key_proj.position":name+".emb_rel_k");
        auto relv=get(bert?prefix+"query_proj.position":name+".emb_rel_v");
        Matrix result(n,x.c);
        float scale=1/std::sqrt(float(bert?192:96));
        std::vector<int> positions(2*n);
        for(int i=1;i<2*n;i++) positions[i]=bucket(i-n)*x.c;
        #pragma omp parallel for schedule(static)
        for(int i=0;i<n;i++) {
            float scores[4096];
            for(int h=0;h<x.c;h+=width) {
                for(int j=0;j<n;j++) {
                    float value=dot(q[i]+h,k[j]+h,width);
                    if(bert) {
                        int pos=positions[n+i-j]+h;
                        value+=dot(q[i]+h,relk.data()+pos,width)+dot(k[j]+h,relv.data()+pos,width);
                    } else if(std::abs(i-j)<=4) {
                        value+=dot(q[i]+h,relk.data()+(4+j-i)*width,width);
                    }
                    scores[j]=value*scale;
                }
                softmax(scores,n);
                for(int j=0;j<n;j++) {
                    float* dest=result[i]+h;
                    const float* value=v[j]+h;
                    const float* relative=(!bert && std::abs(i-j)<=4) ? relv.data()+(4+j-i)*width : nullptr;
                    accumulate(dest,value,relative,scores[j],width);
                }
            }
        }
        return conv(result,name+(bert?".output.dense":".conv_o"));
    }

    Matrix deberta(const Utterance& u) {
        Matrix x(u.ids.size(),1024);
        for(int i=0;i<x.n;i++) {
            auto emb=row("embeddings.word_embeddings.weight",u.ids[i]);
            std::copy_n(emb[0],1024,x[i]);
        }
        norm(x,"embeddings.LayerNorm",true);
        auto local=conv(x,"encoder.conv.conv");
        gelu(local);
        for(int i=0;i<depth;i++) {
            string name="encoder.layer."+to_string(i);
            x.add(attention(x,name+".attention",true));
            norm(x,name+".attention.output.LayerNorm",true);
            auto hidden=conv(x,name+".intermediate.dense");
            gelu(hidden);
            x.add(conv(hidden,name+".output.dense"));
            norm(x,name+".output.LayerNorm",true);
            if(!i) {
                x.add(local);
                norm(x,"encoder.conv.LayerNorm",true);
            }
        }
        return x;
    }

    Matrix project(const Matrix& features) {
        if(!blocks) return conv(features,"enc_p.bert_proj");
        Matrix x=conv(features,"adapter.0");
        norm(x,"adapter.1",true);
        for(int b=0;b<blocks;b++) {
            string p="adapter."+to_string(b+2)+".";
            auto q=conv(x,p+"q"),k=conv(x,p+"k"),v=conv(x,p+"v");
            Matrix out(x.n,x.c);
            for(int i=0;i<x.n;i++) for(int h=0;h<x.c;h+=64) {
                float scores[512];
                for(int j=0;j<x.n;j++) scores[j]=dot(q[i]+h,k[j]+h,64)*.125f;
                softmax(scores,x.n);
                for(int j=0;j<x.n;j++)accumulate(out[i]+h,v[j]+h,nullptr,scores[j],64);
            }
            x.add(conv(out,p+"o"));norm(x,p+"n1",true);
            auto hidden=conv(x,p+"f1");gelu(hidden);
            x.add(conv(hidden,p+"f2"));norm(x,p+"n2",true);
        }
        return conv(x,"adapter."+to_string(2+blocks));
    }

    void transformer(Matrix& x,const string& name,const Matrix& speaker) {
        for(int i=0;i<6;i++) {
            if(i==2) x.add(conv(speaker,name+".spk_emb_linear"));
            string idx=to_string(i);
            x.add(attention(x,name+".attn_layers."+idx,false));
            norm(x,name+".norm_layers_1."+idx);
            string ff=name+".ffn_layers."+idx;
            auto hidden=conv(x,ff+".conv_1");
            for(float& v:hidden.data) v=std::max(0.f,v);
            x.add(conv(hidden,ff+".conv_2"));
            norm(x,name+".norm_layers_2."+idx);
        }
    }

    Matrix encode(const Utterance& u,const Matrix& features,const Matrix& speaker) {
        auto projection=project(features);
        auto style=conv(row("style"),"enc_p.style_proj");
        auto phones=get("enc_p.emb.weight"), tones=get("enc_p.tone_emb.weight"), languages=get("enc_p.language_emb.weight");
        Matrix x(2*u.phone.size()+1,192);
        int n=0;
        for(int i=0;i<features.n;i++) {
            int repeat=2*u.counts[i]+(i==0);
            for(int j=0;j<repeat;j++,n++) {
                int p=n%2?u.phone[n/2]:0;
                int t=n%2?u.tone[n/2]:0;
                if(p>=112 || t>=12) throw std::runtime_error("phone or tone");
                for(int d=0;d<192;d++)
                    x[n][d]=(phones[p*192+d]+tones[t*192+d]+languages[(n%2)*192+d]+projection[i][d]+style[0][d])*std::sqrt(192.f);
            }
        }
        transformer(x,"enc_p.encoder",speaker);
        return x;
    }

    void flow(Matrix& z,const Matrix& speaker) {
        for(int layer:{6,4,2,0}) {
            string name="flow.flows."+to_string(layer);
            Matrix half(z.n,96);
            for(int i=0;i<z.n;i++) {
                std::reverse(z[i],z[i]+192);
                std::copy_n(z[i],96,half[i]);
            }
            auto x=conv(half,name+".pre");
            transformer(x,name+".enc",speaker);
            auto shift=conv(x,name+".post");
            for(int i=0;i<z.n;i++) for(int j=0;j<96;j++) z[i][96+j]-=shift[i][j];
        }
    }
};
