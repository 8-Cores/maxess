#include <stdio.h>
#include <string.h>

#define W 80
#define H 24

typedef struct {
    int x, y, w, h;
    const char *label;
} Box;

static char screen[H][W + 1];

static void put(int x, int y, char c) {
    if (x >= 0 && x < W && y >= 0 && y < H)
        screen[y][x] = c;
}

static void draw_box(const Box *b) {
    if (!b || b->w < 2 || b->h < 2)
        return;

    const int x2 = b->x + b->w - 1;
    const int y2 = b->y + b->h - 1;

    for (int x = b->x + 1; x < x2; ++x) {
        put(x, b->y, '-');
        put(x, y2, '-');
    }
    for (int y = b->y + 1; y < y2; ++y) {
        put(b->x, y, '|');
        put(x2, y, '|');
    }

    put(b->x, b->y, '+');
    put(x2, b->y, '+');
    put(b->x, y2, '+');
    put(x2, y2, '+');

    if (b->label) {
        int x = b->x + 1;
        for (const char *p = b->label; *p && x < x2; ++p, ++x)
            put(x, b->y, *p);
    }
}

int main(void) {
    for (int y = 0; y < H; ++y) {
        memset(screen[y], ' ', W);
        screen[y][W] = '\0';
    }

    static const Box boxes[] = {
        {  8,  5, 14, 10, "DEMO A" },
        { 34,  3, 18, 14, "DEMO B" },
        { 61,  8, 13,  9, "DEMO C" },
        { -2, 16, 12,  7, "EDGE"   }
    };

    for (size_t i = 0; i < sizeof(boxes) / sizeof(boxes[0]); ++i)
        draw_box(&boxes[i]);

    printf("\033[2J\033[H");
    puts("ANSI 2D BOX RENDERER — SYNTHETIC DATA ONLY");
    puts("80x24 terminal grid | ASCII outlines | clipped at screen edges");
    putchar('\n');

    for (int y = 0; y < H; ++y)
        puts(screen[y]);

    putchar('\n');
    puts("PASS: renderer completed; no game process or memory was accessed.");
    return 0;
}
