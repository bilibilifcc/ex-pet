#pragma once
#include <QtCore>
#include <windows.h>
#include <bcrypt.h>

// Use Windows CNG's CPU-dispatched SHA-256, streaming the entire file on every
// launch. Keep the digest and the compatibility check independent of timestamps.
inline QByteArray fileSha256(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error("Cannot open shared base file");
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0)))
        throw std::runtime_error("Cannot open SHA-256 provider");
    const auto closeAlg = qScopeGuard([&]{ BCryptCloseAlgorithmProvider(alg, 0); });
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (!BCRYPT_SUCCESS(BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0)))
        throw std::runtime_error("Cannot initialize SHA-256");
    const auto closeHash = qScopeGuard([&]{ BCryptDestroyHash(hash); });
    QByteArray buffer(256 * 1024, Qt::Uninitialized);
    for (;;) {
        const auto n = file.read(buffer.data(), buffer.size());
        if (!n) break;
        if (n < 0 || !BCRYPT_SUCCESS(BCryptHashData(hash,
                reinterpret_cast<PUCHAR>(buffer.data()), static_cast<ULONG>(n), 0)))
            throw std::runtime_error("Cannot hash shared base file");
    }
    QByteArray digest(32, Qt::Uninitialized);
    if (!BCRYPT_SUCCESS(BCryptFinishHash(hash, reinterpret_cast<PUCHAR>(digest.data()), digest.size(), 0)))
        throw std::runtime_error("Cannot finish SHA-256");
    return digest.toHex();
}

// JP-LORA-1 contains only dense F32 pairs, speaker embedding and style bias.
struct Role {
    struct Pair { Vec a,b; };
    std::map<string,Pair> layers;
    Vec speaker,style;
    int rank=0;

    void load(const std::map<string,Entry>& index) {
        auto check=[](bool valid,const char *message){
            if(!valid)throw std::runtime_error(message);
        };
        QFile f("voice.safetensors"); // The host sets the selected voice directory as CWD.
        check(f.open(QFile::ReadOnly) && f.size()>=10 && f.size()<=64*1024*1024,"Missing or oversized role");
        auto bytes=f.read(8);
        check(bytes.size()==8,"Bad role prefix");
        auto n=qFromLittleEndian<quint64>(bytes.constData());
        check(n>0 && n<=1048576 && n+8<=quint64(f.size()),"Bad role header size");
        auto doc=QJsonDocument::fromJson(f.read(n)).object();
        auto meta=doc.take("__metadata__").toObject();
        rank=meta["rank"].toString().toInt();
        check(meta["format"]=="JP-LORA-1" && (rank==2||rank==4||rank==8||rank==16),"Unsupported role format or rank");
        auto verify=[&](QString key,QString path){
            check(fileSha256(path)==meta[key].toString().toLatin1(),"Role and shared base do not match");
        };
        verify("index","index.txt");verify("vocab","vocab.txt");verify("model","model.bin");

        auto tensor=[&](QString key,QJsonArray shape,int count){
            auto t=doc.take(key).toObject();
            auto offsets=t["data_offsets"].toArray();
            check(t["dtype"]=="F32" && t["shape"].toArray()==shape && offsets.size()==2,"Bad role tensor shape");
            int a=offsets[0].toInt(-1),b=offsets[1].toInt(-1);
            check(a>=0 && a%4==0 && b>a && b-a==4LL*count && b<=f.size()-8-qint64(n) && f.seek(8+n+a),"Bad role offsets");
            Vec v(count);
            check(f.read(reinterpret_cast<char*>(v.data()),4LL*count)==4LL*count,"Short role tensor");
            // /fp:fast may remove floating-point isfinite checks.
            for(float x:v) {
                unsigned bits;std::memcpy(&bits,&x,4);
                check((bits&0x7f800000u)!=0x7f800000u,"Non-finite role weight");
            }
            return v;
        };
        speaker=tensor("speaker",{512},512);
        style=tensor("style_bias",{192},192);
        for(const auto& key:doc.keys()){
            if(!key.endsWith(".A"))continue;
            auto name=key.chopped(2);
            auto it=index.find(name.toStdString()+".weight");
            check(it!=index.end(),"Unknown role layer");
            const Entry& e=it->second;
            check(e.kernel>0 && e.kernel%2 && e.in%16==0 && e.out%32==0,"Unsupported role convolution");
            auto a=tensor(key,{rank,e.in*e.kernel},rank*e.in*e.kernel);
            auto &pair=layers[name.toStdString()];
            pair.b=tensor(name+".B",{e.out,rank},e.out*rank);
            pair.a.resize(a.size());
            for(int j=0;j<rank;j++)for(int i=0;i<e.in;i++)for(int k=0;k<e.kernel;k++)
                pair.a[(j*e.kernel+k)*e.in+i]=a[(j*e.in+i)*e.kernel+k];
        }
        check(!layers.empty() && doc.isEmpty(),"Unexpected or missing LoRA pairs");
    }
};
