#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/sha.h>
#define NBKM_SIZE 114u
#define NBDE_HEADER_SIZE 64u
#define NBDE_WRAP_SIZE 384u
#define NBEN_HEADER_SIZE 64u
#define NBEN_TAG_SIZE 16u
#define NBDE_TYPE_NBM 1u
#define NBDE_TYPE_EFI 2u
#pragma pack(push, 1)
typedef struct { uint8_t magic[4]; uint16_t version, algorithm, key_size; uint8_t key_id[8], salt[32], master_key[32], tag[16], reserved[16]; } NBKM_FILE;
#pragma pack(pop)
_Static_assert(sizeof(NBKM_FILE) == NBKM_SIZE, "NBKM v1 layout must be 114 bytes");
static void put16(uint8_t *p, uint16_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static void put64(uint8_t *p, uint64_t v) { unsigned i; for(i=0;i<8;i++) p[i]=(uint8_t)(v>>(i*8)); }
static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0]|((uint16_t)p[1]<<8)); }
static int all_zero(const uint8_t *p,size_t n) { uint8_t x=0; size_t i; for(i=0;i<n;i++) x|=p[i]; return x==0; }
static int read_nbkm(const char *path,NBKM_FILE *key) {
 FILE *f=fopen(path,"rb"); uint8_t extra,digest[SHA256_DIGEST_LENGTH]; int ok=-1;
 if(!f) return -1;
 if(fread(key,1,sizeof(*key),f)!=sizeof(*key)) goto done;
 if(fread(&extra,1,1,f)!=0||ferror(f)) goto done;
 if(memcmp(key->magic,"NBKM",4)||key->version!=1||key->algorithm!=1||key->key_size!=32||!all_zero(key->tag,16)||!all_zero(key->reserved,16)) goto done;
 SHA256(key->master_key,32,digest); if(memcmp(digest,key->key_id,8)) goto done; ok=0;
done: OPENSSL_cleanse(digest,sizeof(digest)); fclose(f); return ok;
}
static int wrap_nbkm(const char *pem,const NBKM_FILE *key,uint8_t wrapped[NBDE_WRAP_SIZE],uint8_t id[16]) {
 FILE *f=fopen(pem,"rb"); EVP_PKEY *pub=NULL; EVP_PKEY_CTX *ctx=NULL; unsigned char *der=NULL; int der_len,rc=-1; size_t out_len=NBDE_WRAP_SIZE; uint8_t digest[SHA256_DIGEST_LENGTH];
 if (!f)
     return -1;
 pub = PEM_read_PUBKEY(f, NULL, NULL, NULL);
 fclose(f);
 if(!pub||EVP_PKEY_base_id(pub)!=EVP_PKEY_RSA||EVP_PKEY_get_bits(pub)!=3072) goto done;
 der_len=i2d_PUBKEY(pub,&der); if(der_len<=0||!der) goto done;
 SHA256(der,(size_t)der_len,digest); memcpy(id,digest,16); OPENSSL_cleanse(digest,sizeof(digest)); OPENSSL_free(der); der=NULL;
 ctx=EVP_PKEY_CTX_new(pub,NULL);
 if(!ctx||EVP_PKEY_encrypt_init(ctx)<=0||EVP_PKEY_CTX_set_rsa_padding(ctx,RSA_PKCS1_OAEP_PADDING)<=0||EVP_PKEY_CTX_set_rsa_oaep_md(ctx,EVP_sha256())<=0||EVP_PKEY_CTX_set_rsa_mgf1_md(ctx,EVP_sha256())<=0||EVP_PKEY_encrypt(ctx,wrapped,&out_len,(const uint8_t *)key,sizeof(*key))<=0||out_len!=NBDE_WRAP_SIZE) goto done;
 rc=0;
done: OPENSSL_free(der); EVP_PKEY_CTX_free(ctx); EVP_PKEY_free(pub); return rc;
}
static int validate_nben(const char *path,uint16_t type,uint64_t *size) {
 uint8_t h[NBEN_HEADER_SIZE]; struct stat st; FILE *f=fopen(path,"rb"); int rc=-1;
 if(!f) return -1;
 if(fread(h,1,sizeof(h),f)!=sizeof(h)||fstat(fileno(f),&st)!=0||st.st_size<(off_t)(NBEN_HEADER_SIZE+NBEN_TAG_SIZE)) goto done;
 if(memcmp(h,"NBEN",4)||get16(h+4)!=2||get16(h+6)!=1||get16(h+36)!=NBEN_TAG_SIZE||get16(h+38)!=type||get16(h+40)!=1) goto done;
 *size=(uint64_t)st.st_size; rc=0;
done: fclose(f); return rc;
}
static int copy_payload(FILE *out,const char *path,uint64_t expected) {
 uint8_t b[16384]; uint64_t total=0; size_t n; FILE *in=fopen(path,"rb"); if(!in) return -1;
 while((n=fread(b,1,sizeof(b),in))!=0) { if(fwrite(b,1,n,out)!=n){fclose(in);return -1;} total+=n; }
 if(ferror(in)||total!=expected){fclose(in);return -1;} fclose(in); return 0;
}
static int write_package(const char *path,const uint8_t h[NBDE_HEADER_SIZE],const uint8_t w[NBDE_WRAP_SIZE],const char *payload,uint64_t size) {
 size_t n=strlen(path)+16; char *tmp=malloc(n); int fd=-1,rc=-1; FILE *f=NULL; if(!tmp)return -1;
 if(snprintf(tmp,n,"%s.tmp.XXXXXX",path)>=(int)n)goto done;
 fd=mkstemp(tmp); if(fd<0)goto done; f=fdopen(fd,"wb"); if(!f){close(fd);fd=-1;goto done;} fd=-1;
 if(fwrite(h,1,NBDE_HEADER_SIZE,f)!=NBDE_HEADER_SIZE||fwrite(w,1,NBDE_WRAP_SIZE,f)!=NBDE_WRAP_SIZE||copy_payload(f,payload,size)||fflush(f)||fsync(fileno(f)))goto done;
 if(fclose(f)){f=NULL;goto done;} f=NULL; if(rename(tmp,path))goto done; rc=0;
done: if(f)fclose(f); if(fd>=0)close(fd); if(rc)unlink(tmp); free(tmp); return rc;
}
static void usage(const char *p) { fprintf(stderr,"Usage: %s build --payload-nben <file> --keyfile <key.nbkm> --artifact-type <nbm|efi> --device-public-key <rsa3072.pem> --output <file.nbde>\n",p); }
static int build(int argc,char **argv) {
 const char *payload=NULL,*keyfile=NULL,*pub=NULL,*out=NULL; uint16_t type=0; uint8_t h[64]={0},wrapped[384]={0},id[16]={0}; NBKM_FILE key; uint64_t size=0; int i,rc=1; memset(&key,0,sizeof(key));
 for(i=1;i<argc;i++){
  if(!strcmp(argv[i],"--payload-nben")&&i+1<argc)payload=argv[++i];
  else if(!strcmp(argv[i],"--keyfile")&&i+1<argc)keyfile=argv[++i];
  else if(!strcmp(argv[i],"--device-public-key")&&i+1<argc)pub=argv[++i];
  else if(!strcmp(argv[i],"--output")&&i+1<argc)out=argv[++i];
  else if(!strcmp(argv[i],"--artifact-type")&&i+1<argc){const char *v=argv[++i]; if(!strcmp(v,"nbm"))type=NBDE_TYPE_NBM; else if(!strcmp(v,"efi"))type=NBDE_TYPE_EFI; else {usage(argv[0]);return 2;}}
  else {usage(argv[0]);return 2;}
 }
 if(!payload||!keyfile||!pub||!out||!type){usage(argv[0]);return 2;}
 if(read_nbkm(keyfile,&key)){fprintf(stderr,"nbde: invalid NBKM v1 key file\n");goto done;}
 if(validate_nben(payload,type,&size)){fprintf(stderr,"nbde: invalid NBEN v2 payload or artifact type mismatch\n");goto done;}
 if(wrap_nbkm(pub,&key,wrapped,id)){fprintf(stderr,"nbde: RSA-3072 OAEP-SHA256 wrapping failed\n");goto done;}
 memcpy(h,"NBDE",4); put16(h+4,1); put16(h+6,1); put16(h+8,type); put16(h+10,64); memcpy(h+12,id,16); put16(h+28,384); put64(h+32,size);
 if(write_package(out,h,wrapped,payload,size)){perror("nbde: atomic package write");goto done;}
 printf("NBDE v1 package created: %s (type=%s, payload=%llu bytes)\n",out,type==NBDE_TYPE_EFI?"efi":"nbm",(unsigned long long)size); rc=0;
done: OPENSSL_cleanse(&key,sizeof(key)); OPENSSL_cleanse(wrapped,sizeof(wrapped)); OPENSSL_cleanse(id,sizeof(id)); OPENSSL_cleanse(h,sizeof(h)); return rc;
}
int main(int argc,char **argv) { if(argc<2){usage(argv[0]);return 2;} if(!strcmp(argv[1],"help")||!strcmp(argv[1],"--help")){usage(argv[0]);return 0;} if(strcmp(argv[1],"build")){fprintf(stderr,"nbde: unknown command %s\n",argv[1]);usage(argv[0]);return 2;} argv++; argc--; return build(argc,argv); }
