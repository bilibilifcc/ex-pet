#include "encoder.h"
#include <iostream>
#include <io.h>
#include <fcntl.h>
#include <windows.h>
#include <psapi.h>

double start;
void metric(const char* name) {
    PROCESS_MEMORY_COUNTERS memory{};
    GetProcessMemoryInfo(GetCurrentProcess(),&memory,sizeof(memory));
    std::cerr<<name<<" "<<omp_get_wtime()-start<<" s, peak "<<memory.PeakWorkingSetSize/1e6<<" MB\n";
}

// Inverse rational quadratic spline in the stochastic duration flow.
float spline(float y,float* p) {
    if(std::abs(y)>=5) return y;
    for(int j=0;j<20;j++) p[j]/=std::sqrt(192.f);
    softmax(p,10);
    softmax(p+10,10);
    auto derivative=[&](int j) {
        if(j==0 || j==10) return 1.f;
        float v=p[19+j];
        return .001f+std::max(v,0.f)+std::log1p(std::exp(-std::abs(v)));
    };
    float x=-5,base=-5;
    for(int j=0;j<10;j++) {
        float width=.01f+9.9f*p[j],height=.01f+9.9f*p[10+j];
        if(y<base+height || j==9) {
            float d=height/width, d0=derivative(j), d1=derivative(j+1);
            float term=(y-base)*(d0+d1-2*d);
            float a=term+height*(d-d0), b=height*d0-term, c=-d*(y-base);
            return x+width*2*c/(-b-std::sqrt(std::max(0.f,b*b-4*a*c)));
        }
        x+=width;
        base+=height;
    }
    return y;
}

struct Voice:Encoder {
    std::mt19937 rng;
    // Use a fixed Marsaglia polar transform so a seed produces the same
    // noise sequence across C++ standard libraries (second sample first).
    bool hasSpare=false;
    float spare=0;
    float normal(std::mt19937& generator) {
        if (hasSpare) { hasSpare=false; return spare; }
        auto uniform=[&] {
            return 2.f*std::min(float(generator())*0x1p-32f,0x1.fffffep-1f)-1.f;
        };
        float x,y,r;
        do { x=uniform(); y=uniform(); r=x*x+y*y; } while (r>=1.f || r==0.f);
        const float scale=std::sqrt(-2.f*std::log(r)/r);
        hasSpare=true;
        spare=x*scale;
        return y*scale;
    }
    void dds(Matrix& x,const string& name) {
        int step=1;
        for(int layer=0;layer<3;layer++,step*=3) {
            string id=to_string(layer);
            auto w=get(name+".convs_sep."+id+".weight");
            auto bias=get(name+".convs_sep."+id+".bias");
            Matrix y(x.n,x.c);
            for(int i=0;i<x.n;i++) for(int j=0;j<x.c;j++) {
                y[i][j]=bias[j]+x[i][j]*w[3*j+1];
                if(i>=step) y[i][j]+=x[i-step][j]*w[3*j];
                if(i+step<x.n) y[i][j]+=x[i+step][j]*w[3*j+2];
            }
            norm(y,name+".norms_1."+id);
            gelu(y);
            y=conv(y,name+".convs_1x1."+id);
            norm(y,name+".norms_2."+id);
            gelu(y);
            x.add(y);
        }
    }

    Matrix duration(const Matrix& x,const Matrix& speaker) {
        auto features=conv(x,"sdp.pre");
        features.add(conv(speaker,"sdp.cond"));
        dds(features,"sdp.convs");
        features=conv(features,"sdp.proj");
        Matrix a(x.n,1),b(x.n,1);
        for(auto* noise:{&a,&b}) for(float& v:noise->data) v=normal(rng)*.8f;
        for(int layer:{7,5,3}) {
            string name="sdp.flows."+to_string(layer);
            std::swap(a,b);
            auto h=conv(a,name+".pre");
            h.add(features);
            dds(h,name+".convs");
            auto params=conv(h,name+".proj");
            for(int i=0;i<x.n;i++) b[i][0]=spline(b[i][0],params[i]);
        }
        float shift=get("sdp.flows.0.m")[0], gain=std::exp(-get("sdp.flows.0.logs")[0]);
        Matrix dp=x;
        dp.add(conv(speaker,"dp.cond"));
        for(string id:{"1","2"}) {
            dp=conv(dp,"dp.conv_"+id);
            for(float& v:dp.data) v=std::max(0.f,v);
            norm(dp,"dp.norm_"+id);
        }
        auto logw=conv(dp,"dp.proj");
        for(int i=0;i<x.n;i++) logw[i][0]=.8f*logw[i][0]+.2f*(b[i][0]-shift)*gain;
        return logw;
    }

    Matrix latent(const Matrix& x,const Matrix& speaker,float speed) {
        auto stats=conv(x,"enc_p.proj");
        auto logw=duration(x,speaker);
        std::vector<int> alignment;
        for(int i=0;i<x.n;i++) {
            float frames=std::ceil(std::exp(logw[i][0])/speed);
            if(!(frames>=0 && frames+alignment.size()<=3445)) throw std::runtime_error("audio exceeds 40 seconds");
            alignment.insert(alignment.end(),int(frames),i);
        }
        if(alignment.empty()) throw std::runtime_error("empty audio");
        Matrix z(alignment.size(),192);
        for(int i=0;i<z.n;i++) {
            auto m=stats[alignment[i]];
            for(int d=0;d<192;d++) z[i][d]=m[d]+normal(rng)*.6f*std::exp(m[d+192]);
        }
        return z;
    }

    void activate(Matrix& x,float slope=.1f) {
        for(float& v:x.data) v=v<0?v*slope:v;
    }

    Vec decode(Matrix x,int trimLeft,int trimRight) {
        constexpr int stride[]={8,8,2,2,2};
        for(int stage=0;stage<5;stage++) {
            activate(x);
            x=conv(x,"dec.ups."+to_string(stage),1,stride[stage]);
            Matrix sum(x.n,x.c);
            Matrix residual(0,0),scratch(x.n,x.c),y(0,0);
            for(int branch=0;branch<3;branch++) {
                string name="dec.resblocks."+to_string(stage*3+branch);
                residual=x;
                for(int j=0;j<3;j++) {
                    for(size_t i=0;i<residual.data.size();i++) {
                        const float v=residual.data[i];
                        scratch.data[i]=v<0?v*.1f:v;
                    }
                    convInto(scratch,y,name+".convs1."+to_string(j),2*j+1);
                    activate(y);
                    convInto(y,scratch,name+".convs2."+to_string(j));
                    residual.add(scratch);
                }
                sum.add(residual);
            }
            x=std::move(sum);
            // Drop redundant context before the expensive high-rate stages.
            if(stage==0 && (trimLeft || trimRight)) {
                x.n-=(trimLeft+trimRight)*stride[0];
                const size_t size=size_t(x.n)*x.c;
                if(trimLeft) std::memmove(x[0],x[trimLeft*stride[0]],size*sizeof(float));
                x.data.resize(size);
            }
            for(float& v:x.data) v/=3;
        }
        activate(x,.01f);
        auto w=get("dec.conv_post.weight");
        Vec samples(x.n);
        #pragma omp parallel for
        for(int i=0;i<x.n;i++) {
            float sum=0;
            for(int j=0;j<16;j++) for(int k=0;k<7;k++) {
                if(unsigned(i+k-3)<unsigned(x.n)) sum+=x[i+k-3][j]*w[j*7+k];
            }
            samples[i]=std::tanh(sum);
        }
        return samples;
    }

    Vec render(const Matrix& z,const Matrix& speaker) {
        Matrix source=conv(z,"dec.conv_pre");
        source.add(conv(speaker,"dec.cond"));
        Vec audio;
        audio.reserve(z.n*512);
        // Each residual stage has radius 5*(1+3+5+1+1+1)=60. Propagating
        // the final radius 3 backwards through the last four upsamplers
        // gives 32, 46, 55, 16 rows respectively. After the first 8x stage
        // only 16 rows (two latent frames) of context per side are needed.
        constexpr int chunk=80,margin=13,remaining=2;
        for(int i=0;i<z.n;i+=chunk) {
            int left=std::max(i-margin,0),right=std::min(z.n,i+chunk+margin);
            Matrix block(right-left,512);
            std::copy_n(source[left],block.data.size(),block[0]);
            int trimLeft=std::max(0,i-left-remaining);
            int trimRight=std::max(0,right-i-chunk-remaining);
            auto samples=decode(std::move(block),trimLeft,trimRight);
            auto first=samples.begin()+(i-left-trimLeft)*512;
            audio.insert(audio.end(),first,first+std::min(chunk,z.n-i)*512);
        }
        return audio;
    }
};

// 44.1 kHz to the P4 mono stream, 80/147 polyphase windowed-sinc FIR.
Vec board_rate(const Vec& audio) {
    constexpr int radius=32;
    constexpr double pi=3.141592653589793, cutoff=0.51;
    float taps[80][2*radius];
    for(int phase=0;phase<80;phase++) {
        double gain=0;
        for(int k=1-radius;k<=radius;k++) {
            double t=k-phase/80.;
            double filter=t==0 ? cutoff : std::sin(pi*cutoff*t)/(pi*t);
            double window=.42+.5*std::cos(pi*t/radius)+.08*std::cos(2*pi*t/radius);
            gain+=(taps[phase][k+radius-1]=filter*window);
        }
        for(auto& tap:taps[phase]) tap/=gain;
    }
    Vec result((audio.size()*80+146)/147);
    for(size_t i=0;i<result.size();i++) {
        int offset=i*147/80, phase=i*147%80;
        for(int k=1-radius;k<=radius;k++) {
            if(size_t(offset+k)<audio.size()) result[i]+=audio[offset+k]*taps[phase][k+radius-1];
        }
    }
    return result;
}

int main(int argc,char** argv) {
    try {
        if(argc==2 && string(argv[1])=="--cpu") {
            std::cout<<isa_name()<<"\n";
            return 0;
        }
        if(argc==2 && string(argv[1])=="resample") {
            _setmode(_fileno(stdin),_O_BINARY);
            _setmode(_fileno(stdout),_O_BINARY);
            Vec data;
            short sample;
            while(std::fread(&sample,2,1,stdin)==1) {
                if(data.size()>=44100*40) throw std::runtime_error("audio exceeds 40 seconds");
                data.push_back(sample);
            }
            for(float value:board_rate(data)) {
                sample=short(std::clamp(value,-32768.f,32767.f));
                std::fwrite(&sample,2,1,stdout);
            }
            return 0;
        }
        start=omp_get_wtime();
        omp_set_num_threads(argc>1?std::clamp(std::stoi(argv[1]),1,8):6);
        float speed=argc>2?std::stof(argv[2]):1.f;
        if(!(speed>=.5f && speed<=2.f)) throw std::runtime_error("invalid speed");
        Utterance u(std::cin);
        Voice net;
        net.rng.seed(argc>3 && string(argv[3])!="random"?std::stoul(argv[3]):std::random_device{}());

        auto features=net.deberta(u);
        metric("bert");
        if(argc>4 && string(argv[4])=="features") {
            auto v=net.project(features);
            _setmode(_fileno(stdout),_O_BINARY);
            std::fwrite(v[0],sizeof(float),v.data.size(),stdout);
            return 0;
        }
        // A legacy JP-Extra card supplies its own speaker and style in model.bin.
        auto speaker=net.row("emb_g.weight");
        if(net.blocks) {
            net.role.load(net.index);
            speaker.data=net.role.speaker;
            metric("role");
        }
        std::vector<unsigned char>().swap(net.codes);
        // Decoder and flow layers need at most half of the encoder scratch space.
        std::vector<unsigned short>(2097152).swap(net.tile);
        auto x=net.encode(u,features,speaker);
        features.data.clear();
        features.data.shrink_to_fit();
        auto z=net.latent(x,speaker,speed);
        x.data.clear();
        x.data.shrink_to_fit();
        metric("duration");
        net.flow(z,speaker);
        metric("flow");
        auto audio=net.render(z,speaker);
        metric("decoder");
        std::vector<unsigned short>().swap(net.tile);
        float peak=0;
        for(float v:audio) peak=std::max(peak,std::abs(v));
        if(!(peak>0 && peak<=1.001f)) throw std::runtime_error("invalid output");
        if(argc>4 && string(argv[4])=="board") audio=board_rate(audio);
        _setmode(_fileno(stdout),_O_BINARY);
        for(float v:audio) {
            short sample=short(std::clamp(v/peak,-1.f,1.f)*32767.f);
            std::fwrite(&sample,2,1,stdout);
        }
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<"\n";
        return 1;
    }
}
