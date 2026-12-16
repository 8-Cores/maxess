#define _FILE_OFFSET_BITS 64
#include <elf.h>
#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

#define META_MAGIC 0xFAB11BAFu
#define MAX_MODULES 4096
#define MAX_RELOCS 4000000

typedef struct { uint64_t off, add; } Reloc;
typedef struct { uint64_t va, off, filesz, memsz; uint32_t flags; } Load;
typedef struct { char *name; uint32_t count; uint64_t methods_va, descriptor_va; } Module;
typedef struct { uint32_t name, ns, byval, decl, parent, element, generic, flags;
 uint32_t field_start, method_start, event_start, property_start, nested_start, interfaces_start;
 uint32_t vtable_start, interface_offsets_start; uint16_t method_count, property_count, field_count, event_count;
 uint16_t nested_count, vtable_count, interface_count, interface_offset_count; uint32_t bitfield, token;
} TypeDef;
typedef struct { uint32_t name, decl, ret, ret_param, param_start, generic, custom, token;
 uint16_t flags, iflags, slot, param_count; } MethodDef;
typedef struct { uint32_t name, type, token; } FieldDef;
typedef struct { uint32_t off, size; } Table;

static unsigned char *elf_data, *meta_data;
static size_t elf_size, meta_size;
static Load loads[32]; static size_t nloads;
static Reloc *relocs; static size_t nrelocs;
static Module modules[MAX_MODULES]; static size_t nmodules;
static uint8_t xor_key; static uint32_t meta_version;

static uint16_t rd16(const void *p){ uint16_t v; memcpy(&v,p,2); return v; }
static uint32_t rd32(const void *p){ uint32_t v; memcpy(&v,p,4); return v; }
static int32_t rdi32(const void *p){ int32_t v; memcpy(&v,p,4); return v; }
static uint64_t rd64(const void *p){ uint64_t v; memcpy(&v,p,8); return v; }
static int range_ok(uint64_t off,uint64_t n,size_t size){ return off<=size && n<=size-off; }
static int map_file(const char *path,unsigned char **data,size_t *size){
 int fd=open(path,O_RDONLY); if(fd<0){perror(path);return -1;} struct stat st;
 if(fstat(fd,&st)||st.st_size<=0){perror("fstat");close(fd);return -1;}
 *size=(size_t)st.st_size; *data=mmap(NULL,*size,PROT_READ|PROT_WRITE,MAP_PRIVATE,fd,0); close(fd);
 if(*data==MAP_FAILED){perror("mmap");return -1;} return 0;
}
static int detect_metadata(void){
 if(meta_size<0x100)return -1;
 for(unsigned k=0;k<256;k++){
  uint32_t magic=rd32(meta_data)^((uint32_t)k*0x01010101u);
  if(magic!=META_MAGIC)continue;
  uint32_t ver=rd32(meta_data+4)^((uint32_t)k*0x01010101u);
  if(ver<16||ver>31)continue;
  int good=1; for(unsigned p=8;p<0x100;p+=8){
   uint32_t o=rd32(meta_data+p)^((uint32_t)k*0x01010101u);
   uint32_t s=rd32(meta_data+p+4)^((uint32_t)k*0x01010101u);
   if(o>meta_size || s>meta_size || (uint64_t)o+s>meta_size){good=0;break;}
  }
  if(good){xor_key=(uint8_t)k;meta_version=ver;for(size_t i=0;i<meta_size;i++)meta_data[i]^=(uint8_t)k;return 0;}
 }
 return -1;
}
static uint64_t va_to_off(uint64_t va){
 for(size_t i=0;i<nloads;i++) if(va>=loads[i].va && va-loads[i].va<loads[i].filesz) return loads[i].off+(va-loads[i].va);
 return UINT64_MAX;
}
static int reloc_cmp(const void *a,const void *b){const Reloc*x=a,*y=b;return x->off<y->off?-1:x->off>y->off?1:0;}
static uint64_t reloc_at(uint64_t va){
 size_t lo=0,hi=nrelocs;while(lo<hi){size_t m=lo+(hi-lo)/2;if(relocs[m].off<va)lo=m+1;else hi=m;}
 return lo<nrelocs&&relocs[lo].off==va?relocs[lo].add:0;
}
static int parse_elf(void){
 if(elf_size<sizeof(Elf64_Ehdr)||memcmp(elf_data,ELFMAG,SELFMAG)||elf_data[EI_CLASS]!=ELFCLASS64||elf_data[EI_DATA]!=ELFDATA2LSB){fprintf(stderr,"Unsupported ELF (expected ELF64 little-endian)\n");return -1;}
 Elf64_Ehdr *eh=(Elf64_Ehdr*)elf_data;
 if(eh->e_phentsize!=sizeof(Elf64_Phdr)||!range_ok(eh->e_phoff,(uint64_t)eh->e_phnum*sizeof(Elf64_Phdr),elf_size))return -1;
 Elf64_Phdr *ph=(Elf64_Phdr*)(elf_data+eh->e_phoff); uint64_t dynoff=0,dynsize=0;
 for(unsigned i=0;i<eh->e_phnum;i++){
  if(ph[i].p_type==PT_LOAD&&nloads<32) loads[nloads++]=(Load){ph[i].p_vaddr,ph[i].p_offset,ph[i].p_filesz,ph[i].p_memsz,ph[i].p_flags};
  if(ph[i].p_type==PT_DYNAMIC){dynoff=ph[i].p_offset;dynsize=ph[i].p_filesz;}
 }
 if(!dynsize||!range_ok(dynoff,dynsize,elf_size))return -1;
 uint64_t rela_va=0,rela_sz=0,rela_ent=sizeof(Elf64_Rela);
 Elf64_Dyn *d=(Elf64_Dyn*)(elf_data+dynoff);size_t nd=dynsize/sizeof(*d);
 for(size_t i=0;i<nd&&d[i].d_tag!=DT_NULL;i++){
  if(d[i].d_tag==DT_RELA)rela_va=d[i].d_un.d_ptr;
  else if(d[i].d_tag==DT_RELASZ)rela_sz=d[i].d_un.d_val;
  else if(d[i].d_tag==DT_RELAENT)rela_ent=d[i].d_un.d_val;
 }
 uint64_t roff=va_to_off(rela_va);if(roff==UINT64_MAX||rela_ent<sizeof(Elf64_Rela)||!range_ok(roff,rela_sz,elf_size)){fprintf(stderr,"DT_RELA unavailable or invalid\n");return -1;}
 nrelocs=(size_t)(rela_sz/rela_ent);if(nrelocs>MAX_RELOCS){fprintf(stderr,"Too many relocations\n");return -1;}
 relocs=calloc(nrelocs,sizeof(*relocs));if(!relocs)return -1;
 for(size_t i=0;i<nrelocs;i++){
  Elf64_Rela r;memcpy(&r,elf_data+roff+i*rela_ent,sizeof(r));
  if(ELF64_R_TYPE(r.r_info)==R_AARCH64_RELATIVE||ELF64_R_TYPE(r.r_info)==R_X86_64_RELATIVE||ELF64_R_TYPE(r.r_info)==R_RISCV_RELATIVE)
   relocs[i]=(Reloc){r.r_offset,(uint64_t)r.r_addend};
  else relocs[i].off=UINT64_MAX;
 }
 size_t w=0;for(size_t i=0;i<nrelocs;i++)if(relocs[i].off!=UINT64_MAX)relocs[w++]=relocs[i];nrelocs=w;
 qsort(relocs,nrelocs,sizeof(*relocs),reloc_cmp);
 return 0;
}
static Table table_at(unsigned p){return (Table){rd32(meta_data+p),rd32(meta_data+p+4)};}
static int table_valid(Table t,uint32_t stride){return stride && t.size%stride==0 && range_ok(t.off,t.size,meta_size);}
static const char *meta_string(Table strings,uint32_t index){
 static char bad[48]; if(index>=strings.size||!range_ok((uint64_t)strings.off+index,1,meta_size)){snprintf(bad,sizeof(bad),"<bad-string-%x>",index);return bad;}
 return (const char*)(meta_data+strings.off+index);
}
static int discover_metadata_registration(uint64_t *reg,Table type_defs){
 uint32_t ndefs=type_defs.size/88;
 for(size_t li=0;li<nloads;li++){
  uint64_t start=loads[li].va,end=start+loads[li].filesz;
  for(uint64_t va=(start+7)&~7ULL;va+112<=end;va+=8){
   uint64_t off=va_to_off(va);if(off==UINT64_MAX)continue;
   uint64_t ntypes=rd64(elf_data+off+48);
   if(!ntypes||ntypes>2000000||rd64(elf_data+off+80)!=ndefs||rd64(elf_data+off+96)!=ndefs)continue;
   uint64_t ptypes=reloc_at(va+56),pfo=reloc_at(va+88),psz=reloc_at(va+104);
   uint64_t ptoff=va_to_off(ptypes),pfoff=va_to_off(pfo),psoff=va_to_off(psz);
   if(!ptypes||!pfo||!psz||ptoff==UINT64_MAX||pfoff==UINT64_MAX||psoff==UINT64_MAX)continue;
   if(!range_ok(ptoff,ntypes*8,elf_size)||!range_ok(pfoff,(uint64_t)ndefs*8,elf_size)||!range_ok(psoff,(uint64_t)ndefs*8,elf_size))continue;
   *reg=va;return 0;
  }
 }
 return -1;
}
static void discover_modules(void){
 for(size_t i=0;i<nrelocs&&nmodules<MAX_MODULES;i++){
  uint64_t nameva=relocs[i].add;uint64_t noff=va_to_off(nameva);if(noff==UINT64_MAX||noff>=elf_size)continue;
  const char *s=(char*)elf_data+noff;size_t len=strnlen(s,256);if(len<5||len==256||strcmp(s+len-4,".dll"))continue;
  uint64_t desc=relocs[i].off;uint64_t countoff=va_to_off(desc+8);uint64_t arr=reloc_at(desc+16);
  if(countoff==UINT64_MAX||!arr||va_to_off(arr)==UINT64_MAX)continue;
  uint32_t count=rd32(elf_data+countoff);if(!count||count>1000000)continue;
  int duplicate=0;for(size_t j=0;j<nmodules;j++)if(!strcmp(modules[j].name,s)){duplicate=1;break;}if(duplicate)continue;
  modules[nmodules++]=(Module){strdup(s),count,arr,desc};
 }
}
static Module *find_module(const char *name){for(size_t i=0;i<nmodules;i++)if(!strcmp(modules[i].name,name))return &modules[i];return NULL;}
static int exec_va(uint64_t va){for(size_t i=0;i<nloads;i++)if((loads[i].flags&PF_X)&&va>=loads[i].va&&va-loads[i].va<loads[i].filesz)return 1;return 0;}
static void usage(const char *p){fprintf(stderr,"Usage: %s <libil2cpp.so> <global-metadata.dat> [output.cs]\n",p);}
int main(int argc,char **argv){
 if(argc<3||argc>4){usage(argv[0]);return 2;}
 if(map_file(argv[1],&elf_data,&elf_size)||map_file(argv[2],&meta_data,&meta_size))return 1;
 if(detect_metadata()){fprintf(stderr,"Could not infer XOR key / valid metadata header\n");return 1;}
 printf("[+] Metadata XOR key: 0x%02x; version: %u\n",xor_key,meta_version);
 if(parse_elf()){fprintf(stderr,"ELF parsing failed\n");return 1;}
 if(meta_version!=31){fprintf(stderr,"This initial C backend currently implements metadata layout v31 only (detected %u).\n",meta_version);return 3;}
 Table strings=table_at(0x18), images=table_at(0xA8), type_defs=table_at(0xA0), methods=table_at(0x30), fields=table_at(0x60), params=table_at(0x58), types=table_at(0x68);
 if(!table_valid(strings,1)||!table_valid(type_defs,88)||!table_valid(methods,40)||!table_valid(fields,12)||!table_valid(params,12)||!table_valid(images,40)||!table_valid(types,16)){fprintf(stderr,"Metadata table bounds/stride validation failed\n");return 1;}
 uint64_t meta_reg=0;if(discover_metadata_registration(&meta_reg,type_defs)){fprintf(stderr,"MetadataRegistration not found automatically\n");return 1;}
 printf("[+] MetadataRegistration: ELF VA 0x%" PRIx64 "\n",meta_reg);
 discover_modules();printf("[+] CodeGenModules discovered: %zu\n",nmodules);
 uint64_t field_arr=reloc_at(meta_reg+88);
 uint32_t ntypes=type_defs.size/88,nmethods=methods.size/40,nfields=fields.size/12,nimages=images.size/40;
 TypeDef *td=calloc(ntypes,sizeof(*td));MethodDef *md=calloc(nmethods,sizeof(*md));FieldDef *fd=calloc(nfields,sizeof(*fd));
 if(!td||!md||!fd)return 1;
 for(uint32_t i=0;i<ntypes;i++){const unsigned char*p=meta_data+type_defs.off+(uint64_t)i*88;TypeDef*t=&td[i];
  t->name=rd32(p);t->ns=rd32(p+4);t->parent=rd32(p+16);t->flags=rd32(p+28);t->field_start=rd32(p+32);t->method_start=rd32(p+36);t->event_start=rd32(p+40);t->property_start=rd32(p+44);t->interfaces_start=rd32(p+52);t->method_count=rd16(p+64);t->property_count=rd16(p+66);t->field_count=rd16(p+68);t->event_count=rd16(p+70);t->interface_count=rd16(p+76);t->bitfield=rd32(p+80);t->token=rd32(p+84);
 }
 for(uint32_t i=0;i<nmethods;i++){const unsigned char*p=meta_data+methods.off+(uint64_t)i*40;MethodDef*m=&md[i];m->name=rd32(p);m->decl=rd32(p+4);m->ret=rd32(p+8);m->ret_param=rd32(p+12);m->param_start=rd32(p+16);m->generic=rd32(p+20);m->custom=rd32(p+24);m->token=rd32(p+28);m->flags=rd16(p+32);m->iflags=rd16(p+34);m->slot=rd16(p+36);m->param_count=rd16(p+38);}
 for(uint32_t i=0;i<nfields;i++){const unsigned char*p=meta_data+fields.off+(uint64_t)i*12;fd[i]=(FieldDef){rd32(p),rd32(p+4),rd32(p+8)};}
 const char *outpath=argc==4?argv[3]:"dump.cs";FILE*out=fopen(outpath,"w");if(!out){perror(outpath);return 1;}
 fprintf(out,"// maxess: offline IL2CPP reconstruction; Metadata v%u; XOR key 0x%02x\n",meta_version,xor_key);
 fprintf(out,"// ELF-relative RVAs; runtime VA is ASLR-dependent and intentionally omitted.\n");
 fprintf(out,"// Images=%u Types=%u Methods=%u CodeGenModules=%zu\n\n",nimages,ntypes,nmethods,nmodules);
 uint64_t total=0,zero=0,bad=0;
 for(uint32_t ii=0;ii<nimages;ii++){
  const unsigned char*p=meta_data+images.off+(uint64_t)ii*40;uint32_t name=rd32(p),start=rd32(p+8),count=rd32(p+12);const char*iname=meta_string(strings,name);Module*mod=find_module(iname);
  fprintf(out,"// Image %u\n// Dll : %s\n",ii,iname);
  if(mod)fprintf(out,"// CodeGenModule: 0x%" PRIx64 " MethodPointers: 0x%" PRIx64 " count=%u\n",mod->descriptor_va,mod->methods_va,mod->count);else fprintf(out,"// CodeGenModule: unresolved\n");
  if((uint64_t)start+count>ntypes){fprintf(stderr,"Image type range invalid\n");fclose(out);return 1;}
  for(uint32_t ti=start;ti<start+count;ti++){
   TypeDef*t=&td[ti];const char*tn=meta_string(strings,t->name),*ns=meta_string(strings,t->ns);
   fprintf(out,"// Namespace: %s\n// TypeDefIndex: %u | Token: 0x%08x\n",ns,ti,t->token);
   fprintf(out,"%s %s %s\n{\n",(t->flags&7)==1?"public":"internal",(t->flags&0x20)?"interface":(t->bitfield&2)?"enum":(t->bitfield&1)?"struct":"class",tn);
   fprintf(out,"\t// Fields\n");
   if(t->field_count && ((uint64_t)t->field_start+t->field_count>nfields)){fprintf(stderr,"Field range invalid at type %u\n",ti);fclose(out);return 1;}
   uint64_t fptr=reloc_at(field_arr+(uint64_t)ti*8);uint64_t foff=va_to_off(fptr);
   for(uint32_t j=0;j<t->field_count;j++){
    FieldDef*f=&fd[t->field_start+j];int32_t off=-1;if(foff!=UINT64_MAX&&range_ok(foff+(uint64_t)j*4,4,elf_size))off=rdi32(elf_data+foff+(uint64_t)j*4);
    if(off<0) fprintf(out,"\t// Field token 0x%08x; typeIndex %u; offset 0xffffffffffffffff\n",f->token,f->type);
    else fprintf(out,"\t// Field token 0x%08x; typeIndex %u; offset 0x%x\n",f->token,f->type,(unsigned)off);
    fprintf(out,"\tpublic /* type index %u */ %s;\n",f->type,meta_string(strings,f->name));
   }
   fprintf(out,"\n\t// Methods\n");
   if(t->method_count && ((uint64_t)t->method_start+t->method_count>nmethods)){fprintf(stderr,"Method range invalid at type %u\n",ti);fclose(out);return 1;}
   for(uint32_t j=0;j<t->method_count;j++){
    uint32_t mi=t->method_start+j;MethodDef*m=&md[mi];uint32_t rid=m->token&0x00ffffffu;uint64_t rva=0;
    if(mod&&rid>0&&rid<=mod->count)rva=reloc_at(mod->methods_va+(uint64_t)(rid-1)*8);
    if(rva&&!exec_va(rva)){bad++;rva=0;}if(rva)total++;else zero++;
    fprintf(out,"\t// RVA: 0x%" PRIx64 "\n\t// Token: 0x%08x | MethodDefIndex: %u\n\tpublic /* return type index %u */ %s();\n",rva,m->token,mi,m->ret,meta_string(strings,m->name));
   }
   fprintf(out,"}\n\n");
  }
 }
 fclose(out);
 printf("[+] Dump written: %s\n[+] Methods with direct RVA: %" PRIu64 "; zero/unresolved: %" PRIu64 "; invalid: %" PRIu64 "\n",outpath,total,zero,bad);
 printf("[!] C backend v1 emits structural C#-style declarations and raw metadata type indices; full IL2CPP type-expression decoding is a subsequent milestone.\n");
 return bad?1:0;
}