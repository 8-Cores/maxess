/*
 * offline_entity_pointset_aabb_probe.c
 *
 * Offline geometric audit for captured Vector3 point sets.
 * Input CSV:
 *   sample_id,entity_tag,point_id,x,y,z
 * A header row is optional. Blank lines and # comments are ignored.
 *
 * This tool does not attach to a process, read memory, or assert that the
 * supplied points are anatomical/body bounds. It reports only the AABB of
 * the supplied point set, preserving that evidence distinction.
 *
 * Build:
 *   clang -std=c11 -O2 -Wall -Wextra -Wconversion -pedantic \
 *     offline_entity_pointset_aabb_probe.c -o offline_entity_pointset_aabb_probe
 * Run:
 *   ./offline_entity_pointset_aabb_probe capture.csv
 */
#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_GROUPS 256u
#define MAX_POINTS 128u
#define TAG_CAP 64u
#define LINE_CAP 512u

typedef struct {
    uint32_t id;
    float v[3];
} Point;

typedef struct {
    uint32_t sample;
    char tag[TAG_CAP];
    Point points[MAX_POINTS];
    size_t count;
    float minv[3], maxv[3];
} Group;

static Group groups[MAX_GROUPS];
static size_t group_count;

static void trim(char *s) {
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
    size_t i = 0;
    while (s[i] && isspace((unsigned char)s[i])) ++i;
    if (i) memmove(s, s + i, strlen(s + i) + 1);
}

static int parse_line(const char *line, uint32_t *sample, char *tag,
                      uint32_t *point_id, float xyz[3]) {
    int used = 0;
    unsigned long s = 0, p = 0;
    char local_tag[TAG_CAP];
    float x, y, z;

    if (sscanf(line, " %lu , %63[^,] , %lu , %f , %f , %f %n",
               &s, local_tag, &p, &x, &y, &z, &used) != 6)
        return 0;

    for (const char *q = line + used; *q; ++q)
        if (!isspace((unsigned char)*q)) return 0;

    if (s > UINT32_MAX || p > UINT32_MAX ||
        !isfinite(x) || !isfinite(y) || !isfinite(z))
        return 0;

    trim(local_tag);
    if (!local_tag[0] || strlen(local_tag) >= TAG_CAP) return 0;

    *sample = (uint32_t)s;
    *point_id = (uint32_t)p;
    memcpy(tag, local_tag, strlen(local_tag) + 1);
    xyz[0] = x; xyz[1] = y; xyz[2] = z;
    return 1;
}

static Group *find_group(uint32_t sample, const char *tag) {
    for (size_t i = 0; i < group_count; ++i)
        if (groups[i].sample == sample &&
            strcmp(groups[i].tag, tag) == 0)
            return &groups[i];

    if (group_count >= MAX_GROUPS) return NULL;
    Group *g = &groups[group_count++];
    memset(g, 0, sizeof(*g));
    g->sample = sample;
    memcpy(g->tag, tag, strlen(tag) + 1);
    for (size_t a = 0; a < 3; ++a) {
        g->minv[a] = INFINITY;
        g->maxv[a] = -INFINITY;
    }
    return g;
}

static int add_point(Group *g, uint32_t id, const float xyz[3]) {
    for (size_t i = 0; i < g->count; ++i)
        if (g->points[i].id == id) return -1;
    if (g->count >= MAX_POINTS) return 0;

    Point *p = &g->points[g->count++];
    p->id = id;
    for (size_t a = 0; a < 3; ++a) {
        p->v[a] = xyz[a];
        if (xyz[a] < g->minv[a]) g->minv[a] = xyz[a];
        if (xyz[a] > g->maxv[a]) g->maxv[a] = xyz[a];
    }
    return 1;
}

static void report(void) {
    puts("RESULT_FORMAT,POINT_SET_AABB_ONLY");
    puts("NOTE,NOT_PROOF_OF_ENTITY_BODY_BOUNDS");
    puts("sample,entity,point_count,min_x,min_y,min_z,max_x,max_y,max_z,span_x,span_y,span_z,status");

    for (size_t i = 0; i < group_count; ++i) {
        const Group *g = &groups[i];
        if (!g->count) continue;
        const float sx = g->maxv[0] - g->minv[0];
        const float sy = g->maxv[1] - g->minv[1];
        const float sz = g->maxv[2] - g->minv[2];

        printf("%u,%s,%zu,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,"
               "%.9g,%.9g,%.9g,%s\n",
               g->sample, g->tag, g->count,
               g->minv[0], g->minv[1], g->minv[2],
               g->maxv[0], g->maxv[1], g->maxv[2],
               sx, sy, sz,
               g->count >= 2 ? "POINT_SET_AABB_COMPUTED"
                             : "INSUFFICIENT_POINTS");
    }
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "Usage: %s capture.csv\n", argv[0]);
        return 2;
    }

    FILE *fp = fopen(argv[1], "r");
    if (!fp) {
        fprintf(stderr, "OPEN_FAILED,%s,%s\n", argv[1], strerror(errno));
        return 1;
    }

    char line[LINE_CAP];
    unsigned long line_no = 0, accepted = 0, rejected = 0, duplicates = 0;
    while (fgets(line, sizeof(line), fp)) {
        ++line_no;
        trim(line);
        if (!line[0] || line[0] == '#') continue;
        if (!strncmp(line, "sample_id,", 10)) continue;

        uint32_t sample = 0, point_id = 0;
        char tag[TAG_CAP];
        float xyz[3];
        if (!parse_line(line, &sample, tag, &point_id, xyz)) {
            fprintf(stderr, "ROW_REJECTED,line=%lu,reason=CSV_OR_NONFINITE\n",
                    line_no);
            ++rejected;
            continue;
        }

        Group *g = find_group(sample, tag);
        if (!g) {
            fprintf(stderr, "CAPACITY_REACHED,groups=%u\n", MAX_GROUPS);
            fclose(fp);
            return 1;
        }

        int added = add_point(g, point_id, xyz);
        if (added < 0) {
            fprintf(stderr, "DUPLICATE_POINT_ID,line=%lu,sample=%u,entity=%s,id=%u\n",
                    line_no, sample, tag, point_id);
            ++duplicates;
        } else if (added == 0) {
            fprintf(stderr, "POINT_CAPACITY_REACHED,line=%lu,sample=%u,entity=%s\n",
                    line_no, sample, tag);
            ++rejected;
        } else {
            ++accepted;
        }
    }

    if (ferror(fp)) {
        fprintf(stderr, "READ_ERROR\n");
        fclose(fp);
        return 1;
    }
    fclose(fp);

    printf("TEST,OFFLINE_ENTITY_POINTSET_AABB_PROBE\n");
    printf("MODE,OFFLINE_FILE_ONLY\n");
    printf("INPUT,%s\n", argv[1]);
    printf("ROWS_ACCEPTED,%lu\nROWS_REJECTED,%lu\nDUPLICATE_IDS,%lu\n",
           accepted, rejected, duplicates);
    printf("GROUPS,%zu\n", group_count);
    report();
    return (accepted > 0 && rejected == 0 && duplicates == 0) ? 0 : 3;
}
