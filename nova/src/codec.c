#include "nova.h"
#include <msgpack.h>
#include <math.h>
#include <string.h>
/* Bounded conversion stays outside the allocation-free decision engine. */
static json_object *convert(msgpack_object v,unsigned depth,bool *ok) {
  if(depth>16){*ok=false;return NULL;}
  switch(v.type) {
  case MSGPACK_OBJECT_NIL:return NULL;
  case MSGPACK_OBJECT_BOOLEAN:return json_object_new_boolean(v.via.boolean);
  case MSGPACK_OBJECT_POSITIVE_INTEGER:
    if(v.via.u64>INT64_MAX){*ok=false;return NULL;}
    return json_object_new_int64((int64_t)v.via.u64);
  case MSGPACK_OBJECT_NEGATIVE_INTEGER:return json_object_new_int64(v.via.i64);
  case MSGPACK_OBJECT_FLOAT32: case MSGPACK_OBJECT_FLOAT64:
    if(!isfinite(v.via.f64)){*ok=false;return NULL;}return json_object_new_double(v.via.f64);
  case MSGPACK_OBJECT_STR:
    if(v.via.str.size>65536){*ok=false;return NULL;}
    return json_object_new_string_len(v.via.str.ptr,(int)v.via.str.size);
  case MSGPACK_OBJECT_ARRAY: {
    if(v.via.array.size>10000){*ok=false;return NULL;}
    json_object *a=json_object_new_array();
    for(uint32_t i=0;i<v.via.array.size&&*ok;i++)json_object_array_add(a,convert(v.via.array.ptr[i],depth+1,ok));
    return a;
  }
  case MSGPACK_OBJECT_MAP: {
    if(v.via.map.size>128){*ok=false;return NULL;}
    json_object *o=json_object_new_object();
    for(uint32_t i=0;i<v.via.map.size&&*ok;i++) {
      msgpack_object_kv *p=&v.via.map.ptr[i]; char key[128];
      if(p->key.type!=MSGPACK_OBJECT_STR||p->key.via.str.size>=sizeof(key)||
        memchr(p->key.via.str.ptr,0,p->key.via.str.size)){*ok=false;break;}
      memcpy(key,p->key.via.str.ptr,p->key.via.str.size);key[p->key.via.str.size]=0;
      json_object_object_add(o,key,convert(p->val,depth+1,ok));
    }
    return o;
  }
  case MSGPACK_OBJECT_EXT: {
    /* MessagePack timestamp extension (-1), used by some feed versions. */
    if(v.via.ext.type!=-1||(v.via.ext.size!=4&&v.via.ext.size!=8&&v.via.ext.size!=12)){*ok=false;return NULL;}
    const unsigned char *p=(const unsigned char *)v.via.ext.ptr; uint64_t sec=0,ns=0;
    for(uint32_t i=0;i<v.via.ext.size;i++) {
      if(v.via.ext.size==12&&i<4)ns=(ns<<8)|p[i];else sec=(sec<<8)|p[i];
    }
    if(v.via.ext.size==8){ns=sec>>34;sec&=0x3ffffffffULL;}
    if(ns>=1000000000||sec>INT64_MAX/1000){*ok=false;return NULL;}
    return json_object_new_int64((int64_t)(sec*1000+ns/1000000));
  }
  default:*ok=false;return NULL;
  }
}
json_object *n_decode(const void *data,size_t len,bool packed) {
  if(!len||len>1024*1024)return NULL;
  if(!packed) {
    json_tokener *t=json_tokener_new_ex(20);
    json_object *o=json_tokener_parse_ex(t,data,(int)len);
    bool ok=json_tokener_get_error(t)==json_tokener_success;
    size_t end=json_tokener_get_parse_end(t);
    const char *s=data;for(;end<len;end++)if(s[end]!=' '&&s[end]!='\n'&&s[end]!='\r'&&s[end]!='\t')ok=false;
    json_tokener_free(t);if(!ok){json_object_put(o);return NULL;}return o;
  }
  msgpack_unpacked u;msgpack_unpacked_init(&u);size_t offset=0;
  msgpack_unpack_return r=msgpack_unpack_next(&u,data,len,&offset);
  bool ok=(r==MSGPACK_UNPACK_SUCCESS||r==MSGPACK_UNPACK_EXTRA_BYTES)&&offset==len;
  json_object *o=ok?convert(u.data,0,&ok):NULL;
  msgpack_unpacked_destroy(&u);if(!ok){json_object_put(o);return NULL;}return o;
}
