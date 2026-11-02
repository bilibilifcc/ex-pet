#include "pet_service.h"
#include "pet_ui.h"
#include "music_player.h"
#include "storage.h"
#include "wire_protocol.h"
#include "esp_lvgl_port.h"
#include "esp_heap_caps.h"
#include "mbedtls/base64.h"
#include <cJSON.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <vector>
namespace {
constexpr size_t max_audio = 24000 * 4 * 40; // 40 seconds, stereo s16le
int active_fd = -1;
httpd_handle_t service_server;
uint8_t *sprites;
lv_image_dsc_t images[7];
struct Session {
    int fd;
    lyrics_wire::Decoder decoder;
    uint8_t *audio = nullptr;
    size_t bytes = 0, received = 0;
    uint32_t crc = 0;
    ~Session() { heap_caps_free(audio); }
    void abort() { heap_caps_free(audio); audio = nullptr; bytes = received = 0; }
};
const cJSON *item(const cJSON *r, const char *k) { return cJSON_GetObjectItemCaseSensitive(r,k); }
const char *str(const cJSON *r, const char *k) { auto *v=item(r,k); return cJSON_IsString(v) ? v->valuestring : ""; }
bool number(const cJSON *r,const char *k,size_t &out,size_t max) {
    auto *v=item(r,k);
    if (!cJSON_IsNumber(v) || !std::isfinite(v->valuedouble) || v->valuedouble<0 || v->valuedouble>max || floor(v->valuedouble)!=v->valuedouble) return false;
    out=size_t(v->valuedouble); return true;
}
void load_assets() {
    if (sprites || !storage_acquire()) return;
    FILE *f=fopen("/sdcard/pet/yueshefei.bin","rb");
    constexpr size_t bytes=7*320*480*4;
    uint8_t h[12];
    bool ok=f && fread(h,1,12,f)==12 && !memcmp(h,"PET1",4) && lyrics_wire::read32(h+4)==bytes;
    if (ok) sprites=static_cast<uint8_t *>(heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    ok=ok && sprites && fread(sprites,1,bytes,f)==bytes && fgetc(f)==EOF && !ferror(f) && lyrics_wire::crc32(sprites,bytes)==lyrics_wire::read32(h+8);
    if(f) fclose(f);
    storage_release();
    if (!ok) { heap_caps_free(sprites); sprites=nullptr; return; }
    for(int i=0;i<7;++i) {
        auto &d=images[i]; d.header.magic=LV_IMAGE_HEADER_MAGIC; d.header.cf=LV_COLOR_FORMAT_ARGB8888;
        d.header.w=320; d.header.h=480; d.header.stride=320*4;
        d.data_size=320*480*4; d.data=sprites+i*d.data_size;
    }
    if(lvgl_port_lock(1000)) { pet_ui_set_images(images); lvgl_port_unlock(); }
    else { heap_caps_free(sprites); sprites=nullptr; }
}
const char *receive(Session &s,const cJSON *r) {
    const char *t=str(r,"type");
    if(!strcmp(t,"hello")) { load_assets(); return nullptr; }
    if(!strcmp(t,"pet_text")) {
        size_t emotion;
        if (!cJSON_IsString(item(r,"text")) || strlen(str(r,"text"))>8192 || !number(r,"emotion",emotion,6)) return "invalid_text";
        if(!music_player_request(MusicCommand::Stop)) return "audio_busy";
        if(!lvgl_port_lock(1000)) return "ui_busy";
        pet_ui_apply(str(r,"text"),emotion); lvgl_port_unlock(); return nullptr;
    }
    if(!strcmp(t,"pet_stop")) { s.abort(); return music_player_request(MusicCommand::Stop) ? nullptr : "audio_busy"; }
    if(!strcmp(t,"pet_abort")) { s.abort(); return nullptr; }
    if(!strcmp(t,"pet_begin")) {
        s.abort(); size_t crc;
        if(!number(r,"bytes",s.bytes,max_audio) || !s.bytes || s.bytes%4 || !number(r,"crc",crc,UINT32_MAX)) return "invalid_audio";
        s.crc=crc; s.audio=static_cast<uint8_t *>(heap_caps_malloc(s.bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
        return s.audio ? nullptr : "no_memory";
    }
    if(!s.audio) return "need_begin";
    if(!strcmp(t,"pet_chunk")) {
        size_t offset, decoded=0; const char *data=str(r,"data");
        if(!number(r,"offset",offset,s.bytes) || offset!=s.received || !*data || strlen(data)>16384) return "invalid_chunk";
        if(mbedtls_base64_decode(s.audio+s.received,s.bytes-s.received,&decoded,reinterpret_cast<const uint8_t *>(data),strlen(data)) || !decoded) return "invalid_base64";
        s.received+=decoded; return nullptr;
    }
    if(!strcmp(t,"pet_commit")) {
        if(s.received!=s.bytes || lyrics_wire::crc32(s.audio,s.bytes)!=s.crc) return "audio_crc";
        if(!music_player_speech(s.audio,s.bytes)) return "audio_busy";
        s.audio=nullptr; s.bytes=s.received=0; return nullptr;
    }
    return "unknown_type";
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
    if(packet.type!=HTTPD_WS_TYPE_BINARY || packet.len>24*1024 || !packet.len) return ESP_ERR_INVALID_SIZE;
    std::vector<uint8_t> data(packet.len); packet.payload=data.data();
    ret=httpd_ws_recv_frame(req,&packet,packet.len); if(ret!=ESP_OK) return ret;
    s->decoder.feed(data.data(),data.size(),[&](const std::string &json){
        auto *r=cJSON_ParseWithLength(json.c_str(),json.size()); size_t seq,v;
        if(!r) return;
        if(number(r,"seq",seq,2147483647) && number(r,"v",v,1) && v==1) {
            const char *error=receive(*s,r);
            auto *ack=cJSON_CreateObject(); cJSON_AddNumberToObject(ack,"v",1); cJSON_AddNumberToObject(ack,"seq",seq);
            cJSON_AddBoolToObject(ack,"ok",!error); cJSON_AddStringToObject(ack,"error",error?error:"");
            cJSON_AddStringToObject(ack,"pet_capability","pet_pcm24_v1"); cJSON_AddBoolToObject(ack,"assets_ready",sprites!=nullptr);
            char *body=cJSON_PrintUnformatted(ack);
            if(body) { auto frame=lyrics_wire::encode(body); httpd_ws_frame_t response={}; response.type=HTTPD_WS_TYPE_BINARY; response.payload=frame.data(); response.len=frame.size(); httpd_ws_send_frame(req,&response); cJSON_free(body); }
            cJSON_Delete(ack);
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
