#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
static enum MHD_Result reply(struct MHD_Connection *c,unsigned code,const char *body,const char *type) {
    struct MHD_Response *r=MHD_create_response_from_buffer(strlen(body),(void *)body,MHD_RESPMEM_MUST_COPY);
    if(!r)return MHD_NO;
    MHD_add_response_header(r,"Content-Type",type);MHD_add_response_header(r,"Cache-Control","no-store");
    MHD_add_response_header(r,"X-Content-Type-Options","nosniff");
    MHD_add_response_header(r,"Content-Security-Policy","default-src 'self'; script-src 'self'; style-src 'self'; object-src 'none'; base-uri 'none'; frame-ancestors 'none'");
    enum MHD_Result result=MHD_queue_response(c,code,r);MHD_destroy_response(r);return result;
}
static enum MHD_Result handler(void *cls,struct MHD_Connection *c,const char *url,const char *method,const char *version,const char *upload,size_t *size,void **con_cls) {
    (void)version;(void)upload;(void)size;(void)con_cls;App *a=cls;
    if(strcmp(method,"GET"))return reply(c,405,"{\"error\":\"read-only API\"}","application/json");
    if(!strcmp(url,"/healthz"))return reply(c,atomic_load(&a->storage_failed)?503:200,atomic_load(&a->storage_failed)?"storage failed":"ok","text/plain");
    json_object *o=NULL;
    if(!strcmp(url,"/api/state")) {
        App *snapshot=calloc(1,sizeof(*snapshot));if(!snapshot)return MHD_NO;
        pthread_mutex_lock(&a->lock);snapshot->engine=a->published;pthread_mutex_unlock(&a->lock);
        snapshot->session=a->session;snapshot->db_ok=atomic_load(&a->db_ok);snapshot->running=atomic_load(&a->running);
        snprintf(snapshot->mode,sizeof(snapshot->mode),"%s",a->mode);
        o=app_snapshot(snapshot,true);
        unsigned tail=a->queue?atomic_load(&a->queue->tail):0;
        unsigned depth=a->queue?atomic_load(&a->queue->head)-tail:0;
        json_object_object_add(o,"queue_depth",json_object_new_int((int)depth));free(snapshot);
    } else if(!strcmp(url,"/api/sessions")) {
        pthread_mutex_lock(&a->db_lock);o=db_sessions(a);pthread_mutex_unlock(&a->db_lock);
        if(!o)return reply(c,503,"{\"error\":\"database unavailable\"}","application/json");
    } else if(!strcmp(url,"/api/session")) {
        const char *id=MHD_lookup_connection_value(c,MHD_GET_ARGUMENT_KIND,"id");
        if(!id||!id[0]||strlen(id)>18)return reply(c,400,"{\"error\":\"invalid session id\"}","application/json");
        for(const char *p=id;*p;p++)if(!isdigit((unsigned char)*p))return reply(c,400,"{\"error\":\"invalid session id\"}","application/json");
        pthread_mutex_lock(&a->db_lock);o=db_session(a,id);pthread_mutex_unlock(&a->db_lock);
        if(!o)return reply(c,404,"{\"error\":\"session not found\"}","application/json");
    }
    if(o){enum MHD_Result r=reply(c,200,json_object_to_json_string_ext(o,JSON_C_TO_STRING_PLAIN),"application/json");json_object_put(o);return r;}
    const char *path=NULL,*type=NULL;
    if(!strcmp(url,"/")){path="web/index.html";type="text/html; charset=utf-8";}
    else if(!strcmp(url,"/app.js")){path="web/app.js";type="text/javascript";}
    else if(!strcmp(url,"/style.css")){path="web/style.css";type="text/css";}
    else return reply(c,404,"not found","text/plain");
    FILE *f=fopen(path,"rb");if(!f)return reply(c,500,"asset missing","text/plain");
    char *buf=malloc(65537);if(!buf){fclose(f);return MHD_NO;}
    size_t n=fread(buf,1,65536,f);fclose(f);buf[n]=0;
    enum MHD_Result r=reply(c,200,buf,type);free(buf);return r;
}
bool http_start(App *a,unsigned short port) {
    a->http=MHD_start_daemon(MHD_USE_INTERNAL_POLLING_THREAD,port,NULL,NULL,handler,a,
        MHD_OPTION_CONNECTION_TIMEOUT,(unsigned int)5,MHD_OPTION_CONNECTION_LIMIT,(unsigned int)32,
        MHD_OPTION_CONNECTION_MEMORY_LIMIT,(size_t)32768,MHD_OPTION_END);
    return a->http!=NULL;
}
void http_stop(App *a){if(a->http){MHD_stop_daemon(a->http);a->http=NULL;}}
