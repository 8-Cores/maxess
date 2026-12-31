/* Generated from the established th_manual_w2s_candidate_probe.c read path. */
/*
 * th_manual_w2s_candidate_probe.c
 * Read-only integrated spatial probe for com.dts.freefireth (ARM32/ELF32).
 *
 * Reuses the established MatchGame.m_ReplicationEntitis traversal and the
 * unaligned IL2CPP class-name string handling. It does NOT invoke Unity code.
 *
 * IMPORTANT:
 * Candidate-A root Transform XYZ is emitted using the established world-position semantics; raw parent index remains available as a runtime diagnostic.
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

#define PLAYER_TRANSFORM 0x38u
#define PLAYER_USE_PHYSICAL_CCT 0x1C0u
#define PLAYER_LEGACY_CCT 0x388u
#define PLAYER_HEIGHT_OVERRIDE 0xB10u
#define PLAYER_OVERRIDE_HEIGHT 0xB14u
#define PLAYER_OVERRIDE_CENTER_Y 0xB18u
#define CCT_NATIVE_HEIGHT 0x64u
#define CCT_NATIVE_RADIUS 0x68u
#define CCT_NATIVE_CENTER 0x6Cu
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

#if defined(__GNUC__)
#define PACKED __attribute__((packed))
#else
#define PACKED
#endif
#define FRAME_MAGIC 0x48544646u /* "FFTH", little-endian */
#define FRAME_VERSION 1u
#define FRAME_OK 0u
#define FRAME_TARGET_MISSING 1u
#define FRAME_DRIVER_FAILED 2u
#define FRAME_CONTEXT_FAILED 3u
#define FRAME_CAMERA_INVALID 4u
#define MAX_WIRE_ENTITIES 128u
#define FLAG_LOCAL 1u
#define FLAG_TEAMMATE 2u
#define FLAG_BOUNDS_VALID 4u

typedef struct PACKED {
    uint32_t magic;
    uint16_t version, header_size;
    uint32_t status, pid, camera, dictionary_count, width, height;
    uint8_t view_dirty, projection_dirty;
    uint16_t reserved;
    float view[16], projection[16], viewport[4];
    uint32_t entity_count;
} FrameHeader;

_Static_assert(sizeof(FrameHeader) == 184, "binary frame header size mismatch");

typedef struct PACKED {
    uint32_t dictionary_index, flags;
    float xyz[3];
    float height, radius, center[3];
} EntityRecord;
_Static_assert(sizeof(EntityRecord) == 40, "binary entity record size mismatch");

static void emit_status(uint32_t status) {
    FrameHeader h;
    memset(&h, 0, sizeof(h));
    h.magic = FRAME_MAGIC;
    h.version = FRAME_VERSION;
    h.header_size = (uint16_t)sizeof(h);
    h.status = status;
    fwrite(&h, sizeof(h), 1, stdout);
    fflush(stdout);
}

static int object_ptr(uint32_t p);
static int ru32(uintptr_t a, uint32_t *v);
static int ru8(uintptr_t a, uint8_t *v);
static int rf32(uintptr_t a, float *v);

static int get_legacy_bounds(uint32_t player, float *height,
                             float *radius, float center[3]) {
    uint8_t physical = 0, override_active = 0;
    uint32_t wrapper = 0, native = 0;
    if (!ru8((uintptr_t)player + PLAYER_USE_PHYSICAL_CCT, &physical) ||
        physical != 0) return 0; /* PhysicalCCT center path is not used here. */
    if (!ru32((uintptr_t)player + PLAYER_LEGACY_CCT, &wrapper) ||
        !object_ptr(wrapper) ||
        !ru32((uintptr_t)wrapper + MANAGED_NATIVE, &native) ||
        !object_ptr(native) ||
        !rf32((uintptr_t)native + CCT_NATIVE_HEIGHT, height) ||
        !rf32((uintptr_t)native + CCT_NATIVE_RADIUS, radius) ||
        !rf32((uintptr_t)native + CCT_NATIVE_CENTER + 0x00u, &center[0]) ||
        !rf32((uintptr_t)native + CCT_NATIVE_CENTER + 0x04u, &center[1]) ||
        !rf32((uintptr_t)native + CCT_NATIVE_CENTER + 0x08u, &center[2]))
        return 0;

    if (!ru8((uintptr_t)player + PLAYER_HEIGHT_OVERRIDE, &override_active))
        return 0;
    if (override_active) {
        if (!rf32((uintptr_t)player + PLAYER_OVERRIDE_HEIGHT, height) ||
            !rf32((uintptr_t)player + PLAYER_OVERRIDE_CENTER_Y, &center[1]))
            return 0;
    }

    if (!isfinite(*height) || !isfinite(*radius) ||
        !isfinite(center[0]) || !isfinite(center[1]) ||
        !isfinite(center[2])) return 0;
    /* Tiny controller dimensions are the observed dead/despawn signature. */
    if (*height <= 0.02f && *radius <= 0.02f) return 2;
    if (*height <= 0.05f || *height > 3.0f ||
        *radius <= 0.02f || *radius > 1.0f) return 0;
    return 1;
}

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
    fprintf(stderr, "MODULE_BASE_%s,0x%08" PRIxPTR "\n", name, *base);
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
int main(void) {
    for (;;) {
        target_pid = find_pid();
        if (target_pid <= 0) {
            emit_status(FRAME_TARGET_MISSING);
            usleep(250000);
            continue;
        }

        fd = open(DEVICE, O_RDWR);
        if (fd < 0) {
            emit_status(FRAME_DRIVER_FAILED);
            usleep(500000);
            continue;
        }

        uintptr_t il2cpp = 0, unity = 0;
        uint32_t match = 0, dict = 0, entries = 0, count = 0, length = 0;
        float view[16], proj[16], rect[4];
        uint32_t camera = 0, width = 0, height = 0;
        uint8_t vd = 0, pd = 0;

        int ok = module_base("libil2cpp.so", &il2cpp) &&
                 module_base("libunity.so", &unity) &&
                 resolve_context(il2cpp, &match, &dict, &entries, &count, &length) &&
                 resolve_camera(unity, match, &camera, view, proj, rect,
                                &width, &height, &vd, &pd);

        if (!ok) {
            emit_status(FRAME_CONTEXT_FAILED);
            close(fd); fd = -1;
            usleep(33333);
            continue;
        }

        int finite = 1;
        for (int i=0; i<16; ++i)
            if (!isfinite(view[i]) || !isfinite(proj[i])) finite = 0;
        for (int i=0; i<4; ++i)
            if (!isfinite(rect[i])) finite = 0;
        if (!finite || width==0 || height==0 ||
            rect[2]<=0.0f || rect[3]<=0.0f) {
            emit_status(FRAME_CAMERA_INVALID);
            close(fd); fd = -1;
            usleep(33333);
            continue;
        }

        Player players[MAX_PLAYERS];
        size_t n = enumerate(entries, length, players, MAX_PLAYERS);
        EntityRecord records[MAX_WIRE_ENTITIES];
        uint32_t out_count = 0;

        for (size_t i=0; i<n && out_count<MAX_WIRE_ENTITIES; ++i) {
            Player *p = &players[i];
            if (!p->flags_valid || p->local || p->teammate) continue;

            float xyz[3], h=0.0f, radius=0.0f, center[3]={0};
            int32_t parent=-1;
            int bounds_state=get_legacy_bounds(p->object,&h,&radius,center);
            if (bounds_state != 1) continue;
            if (!get_candidate_xyz(p->object,xyz,&parent)) continue;
            (void)parent;

            EntityRecord *e=&records[out_count++];
            memset(e,0,sizeof(*e));
            e->dictionary_index=p->index;
            e->flags=FLAG_BOUNDS_VALID;
            e->xyz[0]=xyz[0]; e->xyz[1]=xyz[1]; e->xyz[2]=xyz[2];
            e->height=h; e->radius=radius;
            e->center[0]=center[0]; e->center[1]=center[1]; e->center[2]=center[2];
        }

        FrameHeader frame;
        memset(&frame,0,sizeof(frame));
        frame.magic=FRAME_MAGIC;
        frame.version=FRAME_VERSION;
        frame.header_size=(uint16_t)sizeof(frame);
        frame.status=FRAME_OK;
        frame.pid=(uint32_t)target_pid;
        frame.camera=camera;
        frame.dictionary_count=count;
        frame.width=width; frame.height=height;
        frame.view_dirty=vd; frame.projection_dirty=pd;
        memcpy(frame.view,view,sizeof(view));
        memcpy(frame.projection,proj,sizeof(proj));
        memcpy(frame.viewport,rect,sizeof(rect));
        frame.entity_count=out_count;

        if (fwrite(&frame,sizeof(frame),1,stdout)!=1 ||
            (out_count && fwrite(records,sizeof(EntityRecord),out_count,stdout)!=out_count)) {
            close(fd); fd=-1;
            return 2;
        }
        fflush(stdout);
        close(fd); fd=-1;
        usleep(33333); /* ~30 Hz acquisition cadence */
    }
    return 0;
}
