#include "nova.h"
#include <msgpack.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void str(msgpack_packer *p,const char *v){msgpack_pack_str(p,strlen(v));msgpack_pack_str_body(p,v,strlen(v));}
int main(void) {
  msgpack_sbuffer b;msgpack_sbuffer_init(&b);msgpack_packer p;msgpack_packer_init(&p,&b,msgpack_sbuffer_write);
  msgpack_pack_array(&p,1);msgpack_pack_map(&p,7);
  str(&p,"T");str(&p,"q");str(&p,"S");str(&p,"SPY261223C00710000");
  str(&p,"bp");msgpack_pack_double(&p,2.1);str(&p,"ap");msgpack_pack_double(&p,2.2);
  str(&p,"bs");msgpack_pack_int(&p,1);str(&p,"as");msgpack_pack_int(&p,2);
  str(&p,"t");str(&p,"2026-12-22T14:30:00.123456Z");
  json_object *o=n_decode(b.data,b.size,true);assert(o&&json_object_array_length(o)==1);
  json_object *q=json_object_array_get_idx(o,0);assert(n_number(q,"bp")==2.1&&n_timestamp(n_member(q,"t"))>0);
  assert(!n_decode(b.data,b.size-1,true));json_object_put(o);msgpack_sbuffer_destroy(&b);
  const char *good="[{\"T\":\"success\",\"msg\":\"authenticated\"}]";
  o=n_decode(good,strlen(good),false);assert(o);json_object_put(o);
  assert(!n_decode("[] junk",7,false));assert(!n_decode("\x91\xc1",2,true));
  /* Timestamp extension 32-bit seconds. */
  const unsigned char ext[]={0xd6,0xff,0x65,0x53,0xf1,0x00};
  o=n_decode(ext,sizeof(ext),true);assert(json_object_get_int64(o)==1700000000000LL);json_object_put(o);
  puts("NOVA: MessagePack options, truncation, malformed frames, JSON auth and timestamp extension tests passed");
}
