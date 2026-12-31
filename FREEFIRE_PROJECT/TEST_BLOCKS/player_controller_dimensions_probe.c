/*
 * player_controller_dimensions_probe.c
 * Read-only controller/capsule dimensions probe for com.dts.freefireth.
 * PlayerNetwork inherits Player, so each replicated PlayerNetwork object is
 * also the Player instance whose controller fields are sampled.
 *
 * Reuses the established MatchGame.m_ReplicationEntitis traversal, PlayerNetwork
 * discovery, and local/teammate flags. It does NOT invoke Unity code.
 * PhysicalCCT fields are sampled directly. Unity CharacterController dimensions
 * are native-backed getters and are NOT guessed from the managed wrapper.
 *
 * IMPORTANT:
 * Candidate-A record XYZ is emitted as UNCOMPOSED transform-record data.
 * Screen coordinates are diagnostic candidates until parent composition and
 * world-space semantics are independently closed.
 *
 * Termux:
 *   clang -std=c11 -O2 -Wall -Wextra -Wpedantic \
 *     "$HOME/ffth_camera/th_manual_w2s_candidate_probe.c" \
 *     -o "$HOME/ffth_camera/th_manual_w2s_candidate_probe" -lm
 *   su -c "$HOME/ffth_camera/th_manual_w2s_candidate_probe"
 */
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
#include <time.h>
#include <unistd.h>

#define DEVICE "/dev/phmeop"
#define OP_READ_MEM 0x801
#define OP_MODULE_BASE 0x803
#define MAX_PLAYERS 128u
#define MAX_SCAN 10000u
#define ENTRY_STRIDE 0x10u
#define RECORD_STRIDE 0x30u

#define GF_GOT_RVA 0x0A150120u
#define GF_TYPEINFO_RVA 0x0A3E7334u
#define CLASS_STATIC_FIELDS 0x5Cu
#define CLASS_NAME 0x08u
#define CURRENT_MATCH_GAME 0x04u
#define MATCH_REPLICATION_DICT 0x6Cu
#define MATCH_CAMERA_MANAGER 0x78u
#define DICT_ENTRIES 0x0Cu
#define DICT_COUNT 0x10u
#define ARRAY_LENGTH 0x0Cu
#define ARRAY_DATA 0x10u
#define ENTRY_HASH 0x00u
#define ENTRY_VALUE 0x0Cu

#define PLAYER_AVATAR_MANAGER 0x544u
#define AVATAR_MANAGER_AVATAR 0xA8u
#define AVATAR_UMA_DATA 0x14u
#define UMA_LOCAL 0x58u
#define UMA_TEAMMATE 0x59u

#define PLAYER_USE_PHYSICAL_CCT 0x1C0u
#define PLAYER_PHYSICAL_CCT 0x1C4u
#define PLAYER_CHARACTER_CONTROLLER 0x388u
#define PLAYER_HEIGHT_OVERRIDE_FLAG 0xB10u
#define PLAYER_HEIGHT_OVERRIDE 0xB14u
#define PLAYER_CENTER_Y_OVERRIDE 0xB18u

#define PHYSICAL_SKIN_WIDTH 0x18u
#define PHYSICAL_RADIUS 0x1Cu
#define PHYSICAL_HEIGHT 0x20u
#define PHYSICAL_ROTATING_GRAVITY 0x4Eu
#define PHYSICAL_CHARACTER_UP 0x88u
#define PHYSICAL_CHARACTER_FORWARD 0x94u
#define PHYSICAL_CHARACTER_RIGHT 0xA0u
#define PHYSICAL_TRANSFORM 0x188u

#define PLAYER_TRANSFORM 0x38u
#define MANAGED_NATIVE 0x08u
#define NATIVE_HIERARCHY 0x1Cu
#define NATIVE_INDEX 0x20u
#define HIERARCHY_MATRIX_LIST 0x18u
#define HIERARCHY_PARENT_LIST 0x1Cu

#define MANAGER_GAME_CAMERA 0x10u
#define MANAGED_CAMERA_NATIVE 0x08u
#define CAMERA_VIEW 0x60u
#define CAMERA_PROJECTION 0xA0u
#define CAMERA_VIEWPORT_RECT 0x3B4u
#define CAMERA_PROJECTION_DIRTY 0x49Cu
#define CAMERA_VIEW_DIRTY 0x49Eu
#define DISPLAY_SINGLETON_RVA 0x00F258D4u
#define DISPLAY_WIDTH 0xD0u
#define DISPLAY_HEIGHT 0xD4u

typedef struct {
    pid_t pid;
    char *name;
    uintptr_t base;
} ModuleBase;
typedef struct {
    pid_t pid;
    uintptr_t addr;
    void *buffer;
    size_t size;
} CopyMemory;
typedef struct {
    uint32_t object;
    uint32_t index;
    uint8_t local, teammate;
    int flags_valid;
} Player;

static int fd = -1;
static pid_t target_pid = -1;

static int object_ptr(uint32_t p) {
    return p >= 0x10000u && p < 0xF0000000u && (p & 3u) == 0;
}
static int string_ptr(uint32_t p) {
    return p >= 0x10000u && p < 0xF0000000u;
}
static int read_mem(uintptr_t a, void *out, size_t n) {
    CopyMemory q;
    memset(&q, 0, sizeof(q));
    q.pid = target_pid; q.addr = a; q.buffer = out; q.size = n;
    errno = 0;
    int r = ioctl(fd, OP_READ_MEM, &q);
    if (r != (int)n) {
        fprintf(stderr, "READ_FAIL,0x%08" PRIxPTR ",%zu,%d,%d\n",
                a, n, r, errno);
        return 0;
    }
    return 1;
}
static int ru32(uintptr_t a, uint32_t *v) {
    *v = 0; return read_mem(a, v, sizeof(*v));
}
static int ru8(uintptr_t a, uint8_t *v) {
    *v = 0; return read_mem(a, v, sizeof(*v));
}
static int rf32(uintptr_t a, float *v) {
    *v = 0.0f; return read_mem(a, v, sizeof(*v));
}
static int module_base(const char *name, uintptr_t *base) {
    ModuleBase q;
    memset(&q, 0, sizeof(q));
    q.pid = target_pid; q.name = (char *)name;
    errno = 0;
    int r = ioctl(fd, OP_MODULE_BASE, &q);
    if (r != 0 || !q.base) {
        fprintf(stderr, "MODULE_BASE_FAIL,%s,%d,%d\n", name, r, errno);
        return 0;
    }
    *base = q.base;
    printf("MODULE_BASE_%s,0x%08" PRIxPTR "\n", name, *base);
    return 1;
}
static pid_t find_pid(void) {
    FILE *f = popen("ps -A -o PID,NAME", "r");
    if (!f) return -1;
    char line[512], name[256]; int p;
    pid_t found = -1;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%d %255s", &p, name) != 2) continue;
        if (!strcmp(name, "com.dts.freefireth") ||
            !strncmp(name, "com.dts.freefireth:", 19)) {
            found = (pid_t)p; break;
        }
    }
    pclose(f); return found;
}
static int read_string(uint32_t p, char *out, size_t cap) {
    if (!string_ptr(p) || cap < 2) return 0;
    for (size_t i = 0; i < cap - 1; ++i) {
        char c = 0;
        if (!read_mem((uintptr_t)p + i, &c, 1)) return 0;
        out[i] = c;
        if (!c) return 1;
    }
    out[cap - 1] = 0; return 1;
}
static int get_player_flags(uint32_t player, uint8_t *local,
                            uint8_t *teammate) {
    uint32_t am=0, av=0, uma=0;
    if (!ru32((uintptr_t)player + PLAYER_AVATAR_MANAGER, &am) ||
        !object_ptr(am) ||
        !ru32((uintptr_t)am + AVATAR_MANAGER_AVATAR, &av) ||
        !object_ptr(av) ||
        !ru32((uintptr_t)av + AVATAR_UMA_DATA, &uma) ||
        !object_ptr(uma)) return 0;
    return ru8((uintptr_t)uma + UMA_LOCAL, local) &&
           ru8((uintptr_t)uma + UMA_TEAMMATE, teammate);
}
static size_t enumerate(uint32_t entries, uint32_t length,
                        Player *out, size_t cap) {
    size_t n = 0;
    for (uint32_t i=0; i<length && i<MAX_SCAN; ++i) {
        uint64_t ea=(uint64_t)entries+ARRAY_DATA+(uint64_t)i*ENTRY_STRIDE;
        if (ea > UINT32_MAX) break;
        uint32_t hash=0, obj=0, klass=0, namep=0;
        if (!ru32((uintptr_t)ea+ENTRY_HASH,&hash) || (int32_t)hash<0 ||
            !ru32((uintptr_t)ea+ENTRY_VALUE,&obj) || !object_ptr(obj) ||
            !ru32(obj,&klass) || !object_ptr(klass) ||
            !ru32((uintptr_t)klass+CLASS_NAME,&namep)) continue;
        char name[64]={0};
        /* Class-name char* is intentionally NOT subjected to alignment checks. */
        if (!read_string(namep,name,sizeof(name)) ||
            strcmp(name,"PlayerNetwork")) continue;
        if (n>=cap) break;
        Player *p=&out[n++];
        memset(p,0,sizeof(*p)); p->object=obj; p->index=i;
        p->flags_valid=get_player_flags(obj,&p->local,&p->teammate);
    }
    return n;
}
static int resolve_context(uintptr_t il2cpp, uint32_t *match,
                           uint32_t *dict, uint32_t *entries,
                           uint32_t *count, uint32_t *length) {
    uint32_t got=0, klass=0, statics=0;
    uint64_t slot=(uint64_t)il2cpp+GF_GOT_RVA;
    uint64_t cell=(uint64_t)il2cpp+GF_TYPEINFO_RVA;
    if (slot>UINT32_MAX || cell>UINT32_MAX ||
        !ru32((uintptr_t)slot,&got) || got!=(uint32_t)cell ||
        !ru32(got,&klass) || !object_ptr(klass) ||
        !ru32((uintptr_t)klass+CLASS_STATIC_FIELDS,&statics) ||
        !object_ptr(statics) ||
        !ru32((uintptr_t)statics+CURRENT_MATCH_GAME,match) ||
        !object_ptr(*match) ||
        !ru32((uintptr_t)*match+MATCH_REPLICATION_DICT,dict) ||
        !object_ptr(*dict) ||
        !ru32((uintptr_t)*dict+DICT_ENTRIES,entries) ||
        !object_ptr(*entries) ||
        !ru32((uintptr_t)*dict+DICT_COUNT,count) ||
        !ru32((uintptr_t)*entries+ARRAY_LENGTH,length) ||
        *count>*length || *length>MAX_SCAN) return 0;
    return 1;
}
static int resolve_camera(uintptr_t unity, uint32_t match,
                          uint32_t *native, float view[16],
                          float proj[16], float rect[4],
                          uint32_t *width, uint32_t *height,
                          uint8_t *vdirty, uint8_t *pdirty) {
    uint32_t manager=0, managed=0, cam=0, display=0;
    if (!ru32((uintptr_t)match+MATCH_CAMERA_MANAGER,&manager) ||
        !object_ptr(manager) ||
        !ru32((uintptr_t)manager+MANAGER_GAME_CAMERA,&managed) ||
        !object_ptr(managed) ||
        !ru32((uintptr_t)managed+MANAGED_CAMERA_NATIVE,&cam) ||
        !object_ptr(cam)) return 0;
    *native=cam;
    if (!read_mem((uintptr_t)cam+CAMERA_VIEW,view,16*sizeof(float)) ||
        !read_mem((uintptr_t)cam+CAMERA_PROJECTION,proj,16*sizeof(float)) ||
        !read_mem((uintptr_t)cam+CAMERA_VIEWPORT_RECT,rect,4*sizeof(float)) ||
        !ru8((uintptr_t)cam+CAMERA_VIEW_DIRTY,vdirty) ||
        !ru8((uintptr_t)cam+CAMERA_PROJECTION_DIRTY,pdirty)) return 0;
    uint64_t ds=(uint64_t)unity+DISPLAY_SINGLETON_RVA;
    if (ds>UINT32_MAX || !ru32((uintptr_t)ds,&display) ||
        !object_ptr(display) ||
        !ru32((uintptr_t)display+DISPLAY_WIDTH,width) ||
        !ru32((uintptr_t)display+DISPLAY_HEIGHT,height)) return 0;
    return *width>0 && *height>0;
}
static void mul4(const float m[16], const float v[4], float o[4]) {
    for (int r=0;r<4;r++)
        o[r]=m[r]*v[0]+m[4+r]*v[1]+m[8+r]*v[2]+m[12+r]*v[3];
}
static int get_candidate_xyz(uint32_t player, float xyz[3],
                             int32_t *parent_index) {
    uint32_t managed=0,native=0,hier=0,index=0,ml=0,pa=0;
    if (!ru32((uintptr_t)player+PLAYER_TRANSFORM,&managed) ||
        !object_ptr(managed) ||
        !ru32((uintptr_t)managed+MANAGED_NATIVE,&native) ||
        !object_ptr(native) ||
        !ru32((uintptr_t)native+NATIVE_HIERARCHY,&hier) ||
        !object_ptr(hier) ||
        !ru32((uintptr_t)native+NATIVE_INDEX,&index) ||
        !ru32((uintptr_t)hier+HIERARCHY_MATRIX_LIST,&ml) ||
        !object_ptr(ml) ||
        !ru32((uintptr_t)hier+HIERARCHY_PARENT_LIST,&pa) ||
        !object_ptr(pa) || index>=8192u) return 0;
    uint64_t rec=(uint64_t)ml+(uint64_t)index*RECORD_STRIDE;
    uint64_t par=(uint64_t)pa+(uint64_t)index*4u;
    uint32_t pi=0;
    if (rec>UINT32_MAX || par>UINT32_MAX ||
        !rf32((uintptr_t)rec+0x00,&xyz[0]) ||
        !rf32((uintptr_t)rec+0x04,&xyz[1]) ||
        !rf32((uintptr_t)rec+0x08,&xyz[2]) ||
        !ru32((uintptr_t)par,&pi)) return 0;
    *parent_index=(int32_t)pi;
    return isfinite(xyz[0]) && isfinite(xyz[1]) && isfinite(xyz[2]);
}
static void project_candidate(const float xyz[3], const float view[16],
                              const float proj[16], const float rect[4],
                              uint32_t dw, uint32_t dh) {
    float p[4]={xyz[0],xyz[1],xyz[2],1.0f}, v[4], c[4];
    mul4(view,p,v); mul4(proj,v,c);
    printf("VIEW_XYZ,%.6f,%.6f,%.6f\n",v[0],v[1],v[2]);
    printf("CLIP,%.6f,%.6f,%.6f,%.6f\n",c[0],c[1],c[2],c[3]);
    if (!isfinite(c[0]) || !isfinite(c[1]) ||
        !isfinite(c[3]) || c[3]<=0.000001f) {
        printf("W2S_STATUS,BEHIND_OR_INVALID_CLIP_W\n"); return;
    }
    float nx=c[0]/c[3], ny=c[1]/c[3];
    float pixel_x=rect[0]*(float)dw;
    float pixel_y=rect[1]*(float)dh;
    float pixel_w=rect[2]*(float)dw;
    float pixel_h=rect[3]*(float)dh;
    float sx=pixel_x+(nx+1.0f)*0.5f*pixel_w;
    float sy_bottom=pixel_y+(ny+1.0f)*0.5f*pixel_h;
    float sy_top=(float)dh-sy_bottom;
    if (!isfinite(sx)||!isfinite(sy_top)) {
        printf("W2S_STATUS,NONFINITE_SCREEN_COORDINATE\n"); return;
    }
    printf("NDC,%.6f,%.6f\n",nx,ny);
    printf("SCREEN_XY_TOP_LEFT,%.3f,%.3f\n",sx,sy_top);
    printf("INSIDE_VIEWPORT,%s\n",
        sx>=pixel_x && sx<=pixel_x+pixel_w &&
        sy_bottom>=pixel_y && sy_bottom<=pixel_y+pixel_h ? "YES":"NO");
    printf("W2S_STATUS,CANDIDATE_ONLY_UNCOMPOSED_XYZ\n");
}

static int read_vec3(uintptr_t a, float v[3]) {
    return rf32(a,&v[0]) && rf32(a+4,&v[1]) && rf32(a+8,&v[2]);
}
static void print_vec3(const char *key, const float v[3]) {
    printf("%s,%.6f,%.6f,%.6f\n",key,v[0],v[1],v[2]);
}
static void probe_controller_dimensions(uint32_t player) {
    uint8_t use_physical=0, override_active=0;
    uint32_t physical=0, legacy=0;
    float override_height=NAN, override_center_y=NAN;
    int ok = ru8((uintptr_t)player+PLAYER_USE_PHYSICAL_CCT,&use_physical) &&
             ru32((uintptr_t)player+PLAYER_PHYSICAL_CCT,&physical) &&
             ru32((uintptr_t)player+PLAYER_CHARACTER_CONTROLLER,&legacy) &&
             ru8((uintptr_t)player+PLAYER_HEIGHT_OVERRIDE_FLAG,&override_active) &&
             rf32((uintptr_t)player+PLAYER_HEIGHT_OVERRIDE,&override_height) &&
             rf32((uintptr_t)player+PLAYER_CENTER_Y_OVERRIDE,&override_center_y);
    if (!ok) {
        printf("CONTROLLER_READ_STATUS,PARTIAL_READ_FAILURE\n");
        return;
    }
    printf("USE_PHYSICAL_CCT,%u\n",use_physical);
    printf("PHYSICAL_CCT_PTR,0x%08" PRIx32 "\n",physical);
    printf("LEGACY_CHARACTER_CONTROLLER_PTR,0x%08" PRIx32 "\n",legacy);
    printf("PLAYER_HEIGHT_OVERRIDE_ACTIVE,%u\n",override_active);
    printf("PLAYER_HEIGHT_OVERRIDE_RAW,%.6f\n",override_height);
    printf("PLAYER_CENTER_Y_OVERRIDE_RAW,%.6f\n",override_center_y);

    if (use_physical && object_ptr(physical)) {
        float skin=NAN, radius=NAN, height=NAN, up[3], forward[3], right[3];
        uint8_t rotating=0;
        uint32_t tr=0, tr_native=0;
        int dims_ok =
            rf32((uintptr_t)physical+PHYSICAL_SKIN_WIDTH,&skin) &&
            rf32((uintptr_t)physical+PHYSICAL_RADIUS,&radius) &&
            rf32((uintptr_t)physical+PHYSICAL_HEIGHT,&height) &&
            ru8((uintptr_t)physical+PHYSICAL_ROTATING_GRAVITY,&rotating) &&
            read_vec3((uintptr_t)physical+PHYSICAL_CHARACTER_UP,up) &&
            read_vec3((uintptr_t)physical+PHYSICAL_CHARACTER_FORWARD,forward) &&
            read_vec3((uintptr_t)physical+PHYSICAL_CHARACTER_RIGHT,right);
        printf("ACTIVE_CONTROLLER,PHYSICAL_CCT\n");
        printf("PHYSICAL_FIELDS_STATUS,%s\n",dims_ok?"OK":"PARTIAL");
        if (dims_ok) {
            printf("PHYSICAL_SKIN_WIDTH,%.6f\n",skin);
            printf("PHYSICAL_RADIUS,%.6f\n",radius);
            printf("PHYSICAL_HEIGHT,%.6f\n",height);
            printf("PHYSICAL_IS_ROTATING_WITH_GRAVITY,%u\n",rotating);
            print_vec3("PHYSICAL_CHARACTER_UP",up);
            print_vec3("PHYSICAL_CHARACTER_FORWARD",forward);
            print_vec3("PHYSICAL_CHARACTER_RIGHT",right);
            printf("DIMENSION_SANITY,%s\n",
                isfinite(radius)&&isfinite(height)&&radius>0.0f&&height>0.0f&&
                radius<5.0f&&height<10.0f ? "PLAUSIBLE_RANGE_ONLY":"OUTSIDE_OR_INVALID");
        }
        if (ru32((uintptr_t)physical+PHYSICAL_TRANSFORM,&tr) && object_ptr(tr) &&
            ru32((uintptr_t)tr+MANAGED_NATIVE,&tr_native)) {
            printf("PHYSICAL_TRANSFORM_MANAGED,0x%08" PRIx32 "\n",tr);
            printf("PHYSICAL_TRANSFORM_NATIVE,0x%08" PRIx32 "\n",tr_native);
        } else {
            printf("PHYSICAL_TRANSFORM_STATUS,UNAVAILABLE\n");
        }
        printf("PHYSICAL_CENTER_OFFSET,GETTER_NOT_INVOKED\n");
        printf("CENTER_OFFSET_FALLBACK_FORMULA_ONLY,0,SkinWidth+Height*0.5,0\n");
        printf("CENTER_POSITION,NOT_SAMPLED_GETTER_HAS_CONFIGURED_PATH\n");
    } else {
        printf("ACTIVE_CONTROLLER,LEGACY_OR_UNRESOLVED\n");
        if (object_ptr(legacy)) {
            uint32_t native=0;
            if (ru32((uintptr_t)legacy+MANAGED_NATIVE,&native))
                printf("LEGACY_CONTROLLER_NATIVE,0x%08" PRIx32 "\n",native);
            else
                printf("LEGACY_CONTROLLER_NATIVE,READ_FAILED\n");
        } else {
            printf("LEGACY_CONTROLLER_NATIVE,NO_VALID_MANAGED_WRAPPER\n");
        }
        if (override_active) {
            printf("LEGACY_EFFECTIVE_HEIGHT_SOURCE,PLAYER_OVERRIDE\n");
            printf("LEGACY_EFFECTIVE_HEIGHT_CANDIDATE,%.6f\n",override_height);
            printf("LEGACY_EFFECTIVE_CENTER_Y_CANDIDATE,%.6f\n",override_center_y);
        } else {
            printf("LEGACY_EFFECTIVE_HEIGHT_SOURCE,NATIVE_CHARACTERCONTROLLER_GETTER_NOT_READ\n");
            printf("LEGACY_RADIUS_HEIGHT_CENTER,NOT_AVAILABLE_FROM_MANAGED_DUMP_ALONE\n");
        }
    }
    printf("CONTROLLER_READ_STATUS,READ_ONLY_COMPLETE\n");
}

int main(void) {
    printf("TEST,PLAYER_CONTROLLER_DIMENSIONS_PROBE\nMODE,READ_ONLY\n");
    printf("TARGET_PACKAGE,com.dts.freefireth\nTARGET_ABI,ARM32_ELF32\n");
    target_pid=find_pid();
    if (target_pid<=0) { fprintf(stderr,"TARGET_NOT_FOUND\n"); return 1; }
    printf("PID,%d\n",target_pid);
    fd=open(DEVICE,O_RDWR);
    if(fd<0){fprintf(stderr,"DRIVER_OPEN_FAIL,%d,%s\n",errno,strerror(errno));return 1;}
    uintptr_t il2cpp=0,unity=0;
    if(!module_base("libil2cpp.so",&il2cpp) ||
       !module_base("libunity.so",&unity)){close(fd);return 1;}
    uint32_t match=0,dict=0,entries=0,count=0,length=0;
    if(!resolve_context(il2cpp,&match,&dict,&entries,&count,&length)){
        fprintf(stderr,"MATCH_OR_REPLICATION_CONTEXT_INVALID\n");close(fd);return 1;
    }
    printf("MATCH_GAME,0x%08" PRIx32 "\nREPLICATION_DICTIONARY,0x%08" PRIx32
           "\nDICTIONARY_COUNT,%" PRIu32 "\nDICTIONARY_ARRAY_LENGTH,%" PRIu32 "\n",
           match,dict,count,length);
    float view[16],proj[16],rect[4];
    uint32_t camera=0,width=0,height=0; uint8_t vd=0,pd=0;
    if(!resolve_camera(unity,match,&camera,view,proj,rect,&width,&height,&vd,&pd)){
        fprintf(stderr,"CAMERA_OR_DISPLAY_READ_FAILED\n");close(fd);return 1;
    }
    printf("NATIVE_CAMERA,0x%08" PRIx32 "\n",camera);
    printf("DISPLAY_SIZE,%" PRIu32 ",%" PRIu32 "\n",width,height);
    printf("VIEWPORT_RECT,%.6f,%.6f,%.6f,%.6f\n",rect[0],rect[1],rect[2],rect[3]);
    printf("VIEW_DIRTY_RAW,%u\nPROJECTION_DIRTY_RAW,%u\n",vd,pd);
    printf("MATRIX_FRESHNESS,RAW_CACHE_ONLY_DIRTY_FLAGS_NOT_REFRESHED\n");
    printf("VIEW_MATRIX,");
    for(int i=0;i<16;i++)printf("%s%.8g",i?",":"",view[i]);
    printf("\nPROJECTION_MATRIX,");
    for(int i=0;i<16;i++)printf("%s%.8g",i?",":"",proj[i]);
    printf("\n");
    int matrices_finite=1;
    for(int i=0;i<16;i++) if(!isfinite(view[i])||!isfinite(proj[i])) matrices_finite=0;
    if(!matrices_finite){fprintf(stderr,"NONFINITE_MATRIX\n");close(fd);return 1;}
    Player players[MAX_PLAYERS];
    size_t n=enumerate(entries,length,players,MAX_PLAYERS);
    printf("PLAYERNETWORK_COUNT,%zu\n",n);
    printf("DIMENSION_SOURCE,INHERITED_PLAYER_FIELDS_ON_REPLICATED_PLAYERNETWORK\n");
    printf("XYZ_SOURCE,CANDIDATE_A_RECORD_OFFSETS_0_4_8\n");
    printf("XYZ_SEMANTICS,UNCOMPOSED_RECORD_POSITION_NOT_PROVEN_WORLD_SPACE\n");
    printf("TEAM_LABEL_RULE,UMA_LOCAL_AND_TEAMMATE_FLAGS_ONLY\n");
    if(!n){fprintf(stderr,"NO_PLAYERNETWORK_CLASS_MATCHES\n");close(fd);return 1;}
    for(size_t i=0;i<n;i++){
        float xyz[3]; int32_t parent=-1;
        printf("\nPLAYER,%zu\nDICTIONARY_INDEX,%" PRIu32
               "\nPLAYER_NETWORK,0x%08" PRIx32 "\n",
               i,players[i].index,players[i].object);
        if(players[i].flags_valid)
            printf("UMA_FLAGS,isLocalPlayer=%u,isTeammate=%u,RELATION=%s\n",
                players[i].local,players[i].teammate,
                players[i].local?"LOCAL":(players[i].teammate?"TEAMMATE":"NOT_TEAMMATE"));
        else printf("UMA_FLAGS,UNAVAILABLE\n");
        printf("PLAYER_OBJECT_IS_PLAYERNETWORK_SUBCLASS,YES\n");
        probe_controller_dimensions(players[i].object);
        if(!get_candidate_xyz(players[i].object,xyz,&parent)){
            printf("POSITION_STATUS,TRANSFORM_RECORD_READ_FAILED\n");continue;
        }
        printf("PARENT_INDEX_RAW,%" PRId32 "\n",parent);
        printf("TRANSFORM_RECORD_XYZ_UNCOMPOSED,%.6f,%.6f,%.6f\n",
               xyz[0],xyz[1],xyz[2]);
        project_candidate(xyz,view,proj,rect,width,height);
    }
    printf("\nTEST_STATUS,READ_ONLY_COMPLETE\n");
    printf("NO_ENGINE_CALLS,YES\nNO_WRITES_HOOKS_PATCHES,YES\n");
    printf("LIMITATION,NO_PARENT_COMPOSITION_NO_UNITY_API_COMPARISON_NO_BOX\n");
    close(fd); return 0;
}
