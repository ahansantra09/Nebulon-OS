#include "nbs.h"
const char *nbs_error_string(NBS_ERROR e){
 static const char *const s[]={"success","invalid parameter","truncated NBS header or samples","invalid NBS1 magic","unsupported NBS version","unsupported audio codec","sample rate outside supported range","invalid channel count","PCM alignment/byte rate mismatch","invalid sample-data offset","sample data/total size mismatch","reserved fields must be zero"};
 return (unsigned)e<sizeof(s)/sizeof(s[0])?s[e]:"unknown NBS error";
}
NBS_ERROR nbs_validate(const uint8_t*d,size_t n,const char**why){
 const NBS_HEADER*h;uint32_t align,rate;
 if(why)*why=0;if(!d){if(why)*why="null input";return NBS_ERR_PARAMETER;}
 if(n<NBS_HEADER_SIZE){if(why)*why="file shorter than 40-byte header";return NBS_ERR_TRUNCATED;}
 h=(const NBS_HEADER*)d;
 if(h->magic!=NBS_MAGIC){if(why)*why="expected NBS1 magic";return NBS_ERR_MAGIC;}
 if(h->version_major!=1||h->version_minor>0){if(why)*why="unsupported NBS version";return NBS_ERR_VERSION;}
 if(h->codec!=NBS_CODEC_PCM_S16LE||h->bits_per_sample!=16){if(why)*why="v1 supports signed 16-bit little-endian PCM only";return NBS_ERR_CODEC;}
 if(h->channels<1||h->channels>NBS_MAX_CHANNELS){if(why)*why="channels must be mono or stereo";return NBS_ERR_CHANNELS;}
 if(h->sample_rate<NBS_MIN_SAMPLE_RATE||h->sample_rate>NBS_MAX_SAMPLE_RATE){if(why)*why="sample rate outside 8000..192000 Hz";return NBS_ERR_RATE;}
 align=(uint32_t)h->channels*2u;rate=h->sample_rate*align;
 if(h->block_align!=align||h->byte_rate!=rate){if(why)*why="block_align or byte_rate mismatch";return NBS_ERR_ALIGNMENT;}
 if(h->flags||h->reserved){if(why)*why="nonzero reserved field";return NBS_ERR_RESERVED;}
 if(h->data_offset<NBS_HEADER_SIZE||h->data_offset>n){if(why)*why="sample data offset outside file";return NBS_ERR_OFFSET;}
 if(h->data_size==0||h->data_size%align||h->total_size!=n||(uint64_t)h->data_offset+h->data_size!=n){if(why)*why="data_size must contain whole PCM frames and exactly match total_size";return NBS_ERR_SIZE;}
 return NBS_SUCCESS;
}
