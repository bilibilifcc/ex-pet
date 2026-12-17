#include "pet_service.h"
#include "bulk_wire.h"
#include <memory>
#include <string>
#include "pet_ui.h"
#include "pet_playback.h"
#include "storage.h"
#include "wire_protocol.h"
#include "esp_lvgl_port.h"
#include "esp_heap_caps.h"
#include "pet_audio_stream.h"
#include <cJSON.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <vector>
namespace {
int active_fd = -1;
httpd_handle_t service_server;
constexpr size_t frame_bytes = 320 * 480 * 4;
struct Portraits {
    uint8_t *pixels = nullptr;
    lv_image_dsc_t images[7]{};
    size_t size = 0, received = 0;
    uint32_t crc = 0;
    std::string id, name;
    ~Portraits() { heap_caps_free(pixels); }
    bool allocate(size_t bytes, const char *map) {
        size = bytes;
        pixels = static_cast<uint8_t *>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!pixels) return false;
        for (int i = 0; i < 7; ++i) {
            auto &d = images[i];
            d.header.magic = LV_IMAGE_HEADER_MAGIC;
            d.header.cf = LV_COLOR_FORMAT_ARGB8888;
            d.header.w = 320; d.header.h = 480; d.header.stride = 320 * 4;
            d.data_size = frame_bytes;
            d.data = pixels + size_t(map[i] - '0') * frame_bytes;
        }
        return true;
    }
};
std::unique_ptr<Portraits> current;
bool activate(std::unique_ptr<Portraits> &next) {
    if (!lvgl_port_lock(1000)) return false;
    pet_ui_set_images(next->images, next->name.c_str());
    current = std::move(next);
    lvgl_port_unlock();
    return true;
}
struct Session {
    int fd;
    std::unique_ptr<Portraits> staged;
    lyrics_wire::Decoder decoder;
    pet_audio::Stream *stream = nullptr;
    uint32_t crc = 0;
    unsigned unacknowledged = 0;
    bool complete = false;
    ~Session() { clear(!complete); }
    void clear(bool cancel) {
        if (stream) {
            if (cancel) stream->aborted.store(true);
            stream->release(); stream = nullptr;
        }
        complete = false; unacknowledged = 0;
    }
    void abort() { clear(true); }
};
const cJSON *item(const cJSON *r, const char *k) { return cJSON_GetObjectItemCaseSensitive(r,k); }
const char *str(const cJSON *r, const char *k) { auto *v=item(r,k); return cJSON_IsString(v) ? v->valuestring : ""; }
bool number(const cJSON *r,const char *k,size_t &out,size_t max) {
    auto *v=item(r,k);
    if (!cJSON_IsNumber(v) || !std::isfinite(v->valuedouble) || v->valuedouble<0 || v->valuedouble>max || floor(v->valuedouble)!=v->valuedouble) return false;
    out=size_t(v->valuedouble); return true;
}
bool load_assets() {
    if (current && current->id == "builtin") return true;
    if (!storage_acquire()) return false;
    auto next = std::make_unique<Portraits>();
    FILE *f = fopen("/sdcard/pet/yueshefei.bin", "rb");
    constexpr size_t bytes = 7 * frame_bytes;
    uint8_t h[12];
    bool ok = f && fread(h,1,12,f)==12 && !memcmp(h,"PET1",4) && lyrics_wire::read32(h+4)==bytes;
    ok = ok && next->allocate(bytes, "0123456") && fread(next->pixels,1,bytes,f)==bytes &&
         fgetc(f)==EOF && !ferror(f) && lyrics_wire::crc32(next->pixels,bytes)==lyrics_wire::read32(h+8);
    if (f) fclose(f);
    storage_release();
    next->name = "月社妃";
    next->id = "builtin";
    return ok && activate(next);
}
const char *begin_card(Session &s, const cJSON *r) {
    s.staged.reset();
    const char *name = str(r,"name"), *id = str(r,"id"), *map = str(r,"map");
    size_t bytes, crc;
    if (!*name || strlen(name)>60 || strlen(id)!=64 || strlen(map)!=7 ||
        !number(r,"bytes",bytes,7*frame_bytes) || !bytes || bytes%frame_bytes ||
        !number(r,"crc",crc,UINT32_MAX)) return "invalid_card";
    for (int i=0; i<7; ++i)
        if (map[i]<'0' || size_t(map[i]-'0')>=bytes/frame_bytes) return "invalid_card_map";
    auto next = std::make_unique<Portraits>();
    if (!next->allocate(bytes,map)) return "no_memory";
    next->name=name; next->id=id; next->crc=crc;
    s.staged=std::move(next);
    return nullptr;
}
const char *receive(Session &s,const cJSON *r) {
    const char *t=str(r,"type");
    if(!strcmp(t,"hello")) { if (!current) load_assets(); return nullptr; }
    if(!strcmp(t,"pet_card_default")) return load_assets() ? nullptr : "builtin_unavailable";
    if(!strcmp(t,"pet_card_begin")) return begin_card(s,r);
    if(!strcmp(t,"pet_card_commit")) {
        if (!s.staged || s.staged->received != s.staged->size ||
            lyrics_wire::crc32(s.staged->pixels,s.staged->size) != s.staged->crc)
            return "invalid_card_crc";
        return activate(s.staged) ? nullptr : "ui_busy";
    }
    if(!strcmp(t,"pet_text")) {
        size_t emotion;
        if (!cJSON_IsString(item(r,"text")) || strlen(str(r,"text"))>8192 || !number(r,"emotion",emotion,6)) return "invalid_text";
        if(!pet_playback_stop()) return "audio_busy";
        if(!lvgl_port_lock(1000)) return "ui_busy";
        pet_ui_apply(str(r,"text"),emotion); lvgl_port_unlock(); return nullptr;
    }
    if(!strcmp(t,"pet_stop")) { s.abort(); return pet_playback_stop() ? nullptr : "audio_busy"; }
    if(!strcmp(t,"pet_abort")) { s.abort(); return nullptr; }
    if(!strcmp(t,"pet_stream_begin")) {
        s.abort(); size_t crc, bytes, id;
        if(!number(r,"bytes",bytes,pet_audio::max_bytes) || !bytes || bytes%2 ||
            !number(r,"crc",crc,UINT32_MAX) || !number(r,"stream",id,UINT32_MAX) || !id) return "invalid_audio";
        s.crc=crc; s.stream=pet_audio::Stream::create(uint32_t(id),bytes);
        if(!s.stream) return "no_memory";
        if(!pet_playback_stream(s.stream)) { s.abort(); return "audio_busy"; }
        return nullptr;
    }
    if(!strcmp(t,"pet_stream_commit")) {
        if(!s.stream || s.complete) return "need_begin";
        if(s.stream->aborted.load()) return "audio_cancelled";
        if(s.stream->received.load(std::memory_order_acquire)!=s.stream->total ||
            lyrics_wire::crc32(s.stream->data,s.stream->total)!=s.crc) { s.abort(); return "audio_crc"; }
        s.stream->committed.store(true); s.complete=true;
        return nullptr;
    }
    return "unknown_type";
}
void stream_status(cJSON *ack, const Session &s) {
    if (!s.stream) return;
    cJSON_AddNumberToObject(ack,"stream",s.stream->id);
    cJSON_AddNumberToObject(ack,"received",s.stream->received.load(std::memory_order_acquire));
    cJSON_AddNumberToObject(ack,"played",s.stream->played.load());
    cJSON_AddStringToObject(ack,"state",pet_audio::state_name(s.stream->state.load()));
}
void send_ack(httpd_req_t *req, const Session &s, const char *error, bool binary, size_t seq=0) {
    auto *ack=cJSON_CreateObject();
    cJSON_AddNumberToObject(ack,"v",1);
    if(binary) cJSON_AddStringToObject(ack,"type","pet_audio_ack");
    else cJSON_AddNumberToObject(ack,"seq",seq);
    cJSON_AddBoolToObject(ack,"ok",!error);
    cJSON_AddStringToObject(ack,"error",error?error:"");
    cJSON_AddStringToObject(ack,"pet_capability","pet_pcm24_stream_v2");
    cJSON_AddBoolToObject(ack,"assets_ready",current!=nullptr);
    if (!binary && !s.staged) {
        AudioVolume volume;
        if (pet_volume_snapshot(volume)) cJSON_AddNumberToObject(ack, "speaker_volume", volume.percent);
    }
    cJSON_AddStringToObject(ack,"card_protocol","PET1_BLK1");
    cJSON_AddStringToObject(ack,"card_id",current ? current->id.c_str() : "");
    if (s.staged) {
        cJSON_AddStringToObject(ack,"service","LyricsP4");
        cJSON_AddNumberToObject(ack,"offset",s.staged->received);
    }
    cJSON_AddNumberToObject(ack,"chunk_bytes",pet_audio::chunk_bytes);
    cJSON_AddNumberToObject(ack,"window_chunks",pet_audio::window_chunks);
    stream_status(ack,s);
    char *body=cJSON_PrintUnformatted(ack);
    if(body) {
        auto frame=lyrics_wire::encode(body); httpd_ws_frame_t response={};
        response.type=HTTPD_WS_TYPE_BINARY; response.payload=frame.data(); response.len=frame.size();
        httpd_ws_send_frame(req,&response); cJSON_free(body);
    }
    cJSON_Delete(ack);
}
const char *audio_frame(Session &s,const uint8_t *data,size_t size) {
    // PAV2: magic, stream id, byte offset, payload bytes, payload CRC32 (all LE).
    if(size<20 || !s.stream || s.complete) return "need_begin";
    auto *stream=s.stream;
    const size_t offset=lyrics_wire::read32(data+8), bytes=lyrics_wire::read32(data+12);
    const size_t received=stream->received.load(std::memory_order_acquire);
    if(stream->aborted.load()) return "audio_cancelled";
    if(lyrics_wire::read32(data+4)!=stream->id || offset!=received || !bytes || bytes%2 ||
        bytes>pet_audio::chunk_bytes || size!=bytes+20 || bytes>stream->total-received) return "invalid_audio_frame";
    if(lyrics_wire::crc32(data+20,bytes)!=lyrics_wire::read32(data+16)) return "audio_chunk_crc";
    memcpy(stream->data+received,data+20,bytes);
    stream->touched_ms.store(uint32_t(esp_timer_get_time()/1000));
    // Publish only validated, fully copied samples to the audio worker.
    stream->received.store(received+bytes,std::memory_order_release);
    ++s.unacknowledged;
    return nullptr;
}
void close(void *ptr) { auto *s=static_cast<Session *>(ptr); if(active_fd==s->fd) active_fd=-1; delete s; }
esp_err_t handler(httpd_req_t *req) {
    if(req->method==HTTP_GET) {
        if(active_fd>=0) httpd_sess_trigger_close(service_server,active_fd);
        auto *s=new(std::nothrow) Session;
        if(!s) return ESP_ERR_NO_MEM;
        active_fd=s->fd=httpd_req_to_sockfd(req); req->sess_ctx=s; req->free_ctx=close; return ESP_OK;
    }
    auto *s=static_cast<Session *>(req->sess_ctx); if(!s || s->fd!=active_fd) return ESP_FAIL;
    httpd_ws_frame_t packet={}; auto ret=httpd_ws_recv_frame(req,&packet,0);
    if(ret!=ESP_OK) return ret;
    if(packet.type!=HTTPD_WS_TYPE_BINARY || packet.len>bulk_wire::chunk+bulk_wire::header || !packet.len) return ESP_ERR_INVALID_SIZE;
    std::vector<uint8_t> data(packet.len); packet.payload=data.data();
    ret=httpd_ws_recv_frame(req,&packet,packet.len); if(ret!=ESP_OK) return ret;
    if (bulk_wire::matches(data.data(),data.size())) {
        bulk_wire::Block block{};
        if (!bulk_wire::parse(data.data(),data.size(),block) || !s->staged) return ESP_ERR_INVALID_ARG;
        auto &card = *s->staged;
        if (block.total != card.size || block.offset != card.received || !block.size)
            return ESP_ERR_INVALID_SIZE;
        memcpy(card.pixels+card.received, block.data, block.size);
        card.received += block.size;
        send_ack(req,*s,nullptr,false,block.seq);
        return ESP_OK;
    }
    if(data.size()>=4 && !memcmp(data.data(),"PAV2",4)) {
        const char *error=audio_frame(*s,data.data(),data.size());
        const bool final=s->stream && s->stream->received.load()==s->stream->total;
        if(error || final || s->unacknowledged>=pet_audio::window_chunks) {
            send_ack(req,*s,error,true);
            s->unacknowledged=0;
        }
        if(error) s->abort();
        return ESP_OK;
    }
    s->decoder.feed(data.data(),data.size(),[&](const std::string &json){
        auto *r=cJSON_ParseWithLength(json.c_str(),json.size()); size_t seq,v;
        if(!r) return;
        if(number(r,"seq",seq,2147483647) && number(r,"v",v,1) && v==1) {
            const char *error=receive(*s,r);
            send_ack(req,*s,error,false,seq);
        }
        cJSON_Delete(r);
    }); return ESP_OK;
}
}
esp_err_t pet_service_register(httpd_handle_t server) {
    service_server=server;
    load_assets();
    httpd_uri_t uri={}; uri.uri="/pet"; uri.method=HTTP_GET; uri.handler=handler; uri.is_websocket=true;
    return httpd_register_uri_handler(server,&uri);
}
