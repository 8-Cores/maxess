#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define DEVICE "/dev/phmeop"
#define OP_READ_MEM 0x801
#define OP_MODULE_BASE 0x803
#define MAX_SCAN 10000u
#define MAX_ENTITIES 96u
#define MAX_CHAIN 64u
#define STRIDE 0x10u

#define GF_GOT_RVA 0x0A150120u
#define GF_TYPEINFO_RVA 0x0A3E7334u
#define CLASS_STATIC_FIELDS 0x5Cu
#define CLASS_NAME 0x08u
#define CURRENT_MATCH_GAME 0x04u
#define MATCH_REPLICATION_DICT 0x6Cu
#define DICT_ENTRIES 0x0Cu
#define DICT_COUNT 0x10u
#define ARRAY_LENGTH 0x0Cu
#define ARRAY_DATA 0x10u
#define ENTRY_HASH 0x00u
#define ENTRY_VALUE 0x0Cu

#define PLAYER_ROOT 0x38u
#define PLAYER_CHARACTER_CONTROLLER 0x388u
#define PLAYER_HIP_NODE 0x4E0u
#define PLAYER_SHAPE_COMPONENT 0x558u
#define PLAYER_HEIGHT_OVERRIDE_FLAG 0xB10u
#define PLAYER_HEIGHT_OVERRIDE_VALUE 0xB14u
#define PLAYER_STROP_RING 0x94Cu
#define PLAYER_SHADOW 0x1DB8u
#define HIP_NODE_TRANSFORM 0x08u
#define SHADOW_A 0x1Cu
#define SHADOW_B 0x28u

#define MANAGED_NATIVE 0x08u
#define NATIVE_HIERARCHY 0x1Cu
#define NATIVE_INDEX 0x20u
#define HIERARCHY_MATRIX_LIST 0x18u
#define HIERARCHY_PARENT_LIST 0x1Cu
#define RECORD_STRIDE 0x30u

typedef struct { pid_t pid; char *name; uintptr_t base; } ModuleBase;
typedef struct { pid_t pid; uintptr_t addr; void *buffer; size_t size; } CopyMemory;

static int fd=-1;
static pid_t target_pid=-1;

static int ptr_ok(uint32_t p) {
    return p>=0x10000u && p<0xF0000000u && !(p&3u);
}
static int read_mem(uintptr_t a,void *out,size_t n) {
    CopyMemory q={0}; q.pid=target_pid; q.addr=a; q.buffer=out; q.size=n;
    errno=0; return ioctl(fd,OP_READ_MEM,&q)==(int)n;
}
static int r32(uintptr_t a,uint32_t *v) { *v=0; return read_mem(a,v,4); }
static int r8(uintptr_t a,uint8_t *v) { *v=0; return read_mem(a,v,1); }
static pid_t find_pid(void) {
    FILE *f=popen("ps -A -o PID,NAME","r");
    if(!f) return -1;
    char line[512],name[256]; int p; pid_t found=-1;
    while(fgets(line,sizeof(line),f))
        if(sscanf(line,"%d %255s",&p,name)==2 &&
           (!strcmp(name,"com.dts.freefireth") ||
            !strncmp(name,"com.dts.freefireth:",19))) { found=(pid_t)p; break; }
    pclose(f); return found;
}
static int module_base(const char *name,uintptr_t *base) {
    ModuleBase q={0}; q.pid=target_pid; q.name=(char*)name;
    if(ioctl(fd,OP_MODULE_BASE,&q)!=0 || !q.base) return 0;
    *base=q.base; return 1;
}
static int read_cstr(uint32_t p,char *out,size_t cap) {
    if(p<0x10000u || p>=0xF0000000u || cap<2) return 0;
    for(size_t i=0;i<cap-1;i++) {
        char c=0; if(!read_mem((uintptr_t)p+i,&c,1)) return 0;
        out[i]=c; if(!c) return 1;
    }
    out[cap-1]=0; return 1;
}
static int resolve_dict(uintptr_t il2cpp,uint32_t *entries,
                       uint32_t *length,uint32_t *count) {
    uint32_t got=0,klass=0,statics=0,match=0,dict=0;
    uint64_t slot=(uint64_t)il2cpp+GF_GOT_RVA;
    uint64_t cell=(uint64_t)il2cpp+GF_TYPEINFO_RVA;
    if(slot>UINT32_MAX || cell>UINT32_MAX ||
       !r32((uintptr_t)slot,&got) || got!=(uint32_t)cell ||
       !r32(got,&klass) || !ptr_ok(klass) ||
       !r32((uintptr_t)klass+CLASS_STATIC_FIELDS,&statics) || !ptr_ok(statics) ||
       !r32((uintptr_t)statics+CURRENT_MATCH_GAME,&match) || !ptr_ok(match) ||
       !r32((uintptr_t)match+MATCH_REPLICATION_DICT,&dict) || !ptr_ok(dict) ||
       !r32((uintptr_t)dict+DICT_ENTRIES,entries) || !ptr_ok(*entries) ||
       !r32((uintptr_t)dict+DICT_COUNT,count) ||
       !r32((uintptr_t)*entries+ARRAY_LENGTH,length) ||
       *count>*length || *length>MAX_SCAN) return 0;
    return 1;
}
static int is_player_network(uint32_t obj) {
    uint32_t klass=0,namep=0; char name[64]={0};
    return ptr_ok(obj) && r32(obj,&klass) && ptr_ok(klass) &&
        r32((uintptr_t)klass+CLASS_NAME,&namep) &&
        read_cstr(namep,name,sizeof(name)) && !strcmp(name,"PlayerNetwork");
}

typedef struct {
    uint32_t managed,native,hierarchy,index,matrix_list,parent_list;
    int32_t parent;
    uint8_t record[RECORD_STRIDE];
} TransformSample;

static int read_transform(uint32_t managed,TransformSample *s) {
    memset(s,0,sizeof(*s));
    uint32_t raw_parent=0;
    if(!ptr_ok(managed) ||
       !r32((uintptr_t)managed+MANAGED_NATIVE,&s->native) || !ptr_ok(s->native) ||
       !r32((uintptr_t)s->native+NATIVE_HIERARCHY,&s->hierarchy) || !ptr_ok(s->hierarchy) ||
       !r32((uintptr_t)s->native+NATIVE_INDEX,&s->index) || s->index>=8192u ||
       !r32((uintptr_t)s->hierarchy+HIERARCHY_MATRIX_LIST,&s->matrix_list) ||
          !ptr_ok(s->matrix_list) ||
       !r32((uintptr_t)s->hierarchy+HIERARCHY_PARENT_LIST,&s->parent_list) ||
          !ptr_ok(s->parent_list)) return 0;
    uint64_t ra=(uint64_t)s->matrix_list+(uint64_t)s->index*RECORD_STRIDE;
    uint64_t pa=(uint64_t)s->parent_list+(uint64_t)s->index*4u;
    if(ra>UINT32_MAX || pa>UINT32_MAX ||
       !read_mem((uintptr_t)ra,s->record,RECORD_STRIDE) ||
       !r32((uintptr_t)pa,&raw_parent)) return 0;
    s->managed=managed; s->parent=(int32_t)raw_parent;
    uint32_t m2=0,n2=0,i2=0,h2=0;
    if(!r32((uintptr_t)managed+MANAGED_NATIVE,&m2) || m2!=s->native ||
       !r32((uintptr_t)s->native+NATIVE_HIERARCHY,&h2) || h2!=s->hierarchy ||
       !r32((uintptr_t)s->native+NATIVE_INDEX,&i2) || i2!=s->index) return 0;
    return 1;
}
static float f32(const uint8_t *p) {
    float v; memcpy(&v,p,4); return v;
}
static void qrotate(const float q[4],const float v[3],float out[3]) {
    float tx=2.0f*(q[1]*v[2]-q[2]*v[1]);
    float ty=2.0f*(q[2]*v[0]-q[0]*v[2]);
    float tz=2.0f*(q[0]*v[1]-q[1]*v[0]);
    out[0]=v[0]+q[3]*tx+(q[1]*tz-q[2]*ty);
    out[1]=v[1]+q[3]*ty+(q[2]*tx-q[0]*tz);
    out[2]=v[2]+q[3]*tz+(q[0]*ty-q[1]*tx);
}
/* Candidate composition only: child local TRS is composed through each parent.
 * Root parent=-1 must remain unchanged; this is checked on every sample. */
static int compose_world(const TransformSample *child,float out[3],
                         int *depth_out) {
    float v[3]={f32(child->record),f32(child->record+4),f32(child->record+8)};
    int32_t parent=child->parent;
    uint32_t seen[MAX_CHAIN]; int depth=0;
    while(parent>=0) {
        if((uint32_t)parent>=8192u || depth>=MAX_CHAIN) return 0;
        for(int k=0;k<depth;k++) if(seen[k]==(uint32_t)parent) return 0;
        seen[depth++]=(uint32_t)parent;
        uint8_t rec[RECORD_STRIDE]; uint32_t next_raw=0;
        uint64_t ra=(uint64_t)child->matrix_list+(uint64_t)(uint32_t)parent*RECORD_STRIDE;
        uint64_t pa=(uint64_t)child->parent_list+(uint64_t)(uint32_t)parent*4u;
        if(ra>UINT32_MAX || pa>UINT32_MAX ||
           !read_mem((uintptr_t)ra,rec,sizeof(rec)) ||
           !r32((uintptr_t)pa,&next_raw)) return 0;
        float pos[3]={f32(rec),f32(rec+4),f32(rec+8)};
        float q[4]={f32(rec+0x10),f32(rec+0x14),f32(rec+0x18),f32(rec+0x1C)};
        float scale[3]={f32(rec+0x20),f32(rec+0x24),f32(rec+0x28)};
        float scaled[3]={v[0]*scale[0],v[1]*scale[1],v[2]*scale[2]};
        float rotated[3]; qrotate(q,scaled,rotated);
        v[0]=pos[0]+rotated[0];
        v[1]=pos[1]+rotated[1];
        v[2]=pos[2]+rotated[2];
        parent=(int32_t)next_raw;
    }
    if(parent!=-1) return 0;
    for(int k=0;k<3;k++) if(!isfinite(v[k])) return 0;
    memcpy(out,v,sizeof(v)); *depth_out=depth; return 1;
}
static float distance3(const float a[3],const float b[3]) {
    float x=a[0]-b[0],y=a[1]-b[1],z=a[2]-b[2];
    return sqrtf(x*x+y*y+z*z);
}
static void sample_frame(unsigned frame_no) {
    target_pid=find_pid();
    if(target_pid<=0) { puts("STATUS,TARGET_MISSING"); return; }
    fd=open(DEVICE,O_RDWR);
    if(fd<0) { printf("STATUS,DRIVER_OPEN_FAIL,%d\n",errno); return; }
    uintptr_t il2cpp=0; uint32_t entries=0,length=0,count=0;
    if(!module_base("libil2cpp.so",&il2cpp) ||
       !resolve_dict(il2cpp,&entries,&length,&count)) {
        puts("STATUS,CONTEXT_FAIL"); close(fd); fd=-1; return;
    }
    printf("FRAME,%u,pid=%d,dict_count=%u,array_length=%u\n",
           frame_no,target_pid,count,length);
    puts("ENTITY,index,player,height_override,height_override_value,character_controller,shape_component,strop_ring,same_hierarchy,root_parent,hip_parent,hip_depth,root_x,root_y,root_z,"
         "hip_local_x,hip_local_y,hip_local_z,hip_world_x,hip_world_y,hip_world_z,"
         "hip_root_distance,hip_world_valid,root_shadow_error");
    unsigned emitted=0;
    for(uint32_t i=0;i<length && i<MAX_SCAN && emitted<MAX_ENTITIES;i++) {
        uint64_t ea=(uint64_t)entries+ARRAY_DATA+(uint64_t)i*STRIDE;
        if(ea>UINT32_MAX) break;
        uint32_t hash=0,obj=0;
        if(!r32((uintptr_t)ea+ENTRY_HASH,&hash) || (int32_t)hash<0 ||
           !r32((uintptr_t)ea+ENTRY_VALUE,&obj) || !is_player_network(obj)) continue;
        uint32_t root_managed=0,hip_node=0,hip_managed=0,shadow=0;
        uint32_t character_controller=0,shape_component=0,strop_ring=0;
        uint8_t height_override=0; float height_override_value=NAN;
        (void)r8((uintptr_t)obj+PLAYER_HEIGHT_OVERRIDE_FLAG,&height_override);
        (void)read_mem((uintptr_t)obj+PLAYER_HEIGHT_OVERRIDE_VALUE,&height_override_value,4);
        (void)r32((uintptr_t)obj+PLAYER_CHARACTER_CONTROLLER,&character_controller);
        (void)r32((uintptr_t)obj+PLAYER_SHAPE_COMPONENT,&shape_component);
        (void)r32((uintptr_t)obj+PLAYER_STROP_RING,&strop_ring);
        if(!r32((uintptr_t)obj+PLAYER_ROOT,&root_managed) || !ptr_ok(root_managed) ||
           !r32((uintptr_t)obj+PLAYER_HIP_NODE,&hip_node) || !ptr_ok(hip_node) ||
           !r32((uintptr_t)hip_node+HIP_NODE_TRANSFORM,&hip_managed) || !ptr_ok(hip_managed))
            continue;
        TransformSample root,hip;
        if(!read_transform(root_managed,&root) || !read_transform(hip_managed,&hip))
            continue;
        float root_xyz[3]={f32(root.record),f32(root.record+4),f32(root.record+8)};
        float hip_local[3]={f32(hip.record),f32(hip.record+4),f32(hip.record+8)};
        float hip_world[3]={NAN,NAN,NAN}; int depth=-1;
        int hip_ok=compose_world(&hip,hip_world,&depth);
        uint32_t root_check=0,node_check=0,hip_check=0;
        int chain_coherent =
            r32((uintptr_t)obj+PLAYER_ROOT,&root_check) && root_check==root_managed &&
            r32((uintptr_t)obj+PLAYER_HIP_NODE,&node_check) && node_check==hip_node &&
            r32((uintptr_t)hip_node+HIP_NODE_TRANSFORM,&hip_check) && hip_check==hip_managed;
        if(!chain_coherent) continue;
        int same_hierarchy=(root.hierarchy==hip.hierarchy);
        float hip_root=hip_ok?distance3(hip_world,root_xyz):NAN;
        float shadow_error=NAN,a[3],b[3];
        if(r32((uintptr_t)obj+PLAYER_SHADOW,&shadow) && ptr_ok(shadow) &&
           read_mem((uintptr_t)shadow+SHADOW_A,a,12) &&
           read_mem((uintptr_t)shadow+SHADOW_B,b,12)) {
            float d[3]={b[0]-a[0],b[1]-a[1],b[2]-a[2]};
            float q[3]={root_xyz[0]-a[0],root_xyz[1]-a[1],root_xyz[2]-a[2]};
            float dd=d[0]*d[0]+d[1]*d[1]+d[2]*d[2];
            float t=dd>1e-8f?(q[0]*d[0]+q[1]*d[1]+q[2]*d[2])/dd:0.0f;
            if(t<0) t=0;
            if(t>1) t=1;
            float ex=q[0]-t*d[0],ey=q[1]-t*d[1],ez=q[2]-t*d[2];
            shadow_error=sqrtf(ex*ex+ey*ey+ez*ez);
        }
        printf("ENTITY,%u,0x%08x,%u,%.5f,0x%08x,0x%08x,0x%08x,%d,%d,%d,%d,%.5f,%.5f,%.5f,"
               "%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%d,%.6f\n",
               i,obj,(unsigned)height_override,height_override_value,
               character_controller,shape_component,strop_ring,
               same_hierarchy,root.parent,hip.parent,depth,
               root_xyz[0],root_xyz[1],root_xyz[2],
               hip_local[0],hip_local[1],hip_local[2],
               hip_world[0],hip_world[1],hip_world[2],
               hip_root,hip_ok,shadow_error);
        emitted++;
    }
    printf("END,entities=%u\n",emitted); fflush(stdout);
    close(fd); fd=-1;
}
int main(void) {
    puts("PROBE,ROOT_HIP_HIERARCHY_COMPOSITION,READ_ONLY,CANDIDATE_ONLY");
    for(unsigned i=0;i<120;i++) { sample_frame(i); usleep(100000); }
    return 0;
}