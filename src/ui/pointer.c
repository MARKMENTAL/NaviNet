#include "ui/pointer.h"

void ui_pointer_draw(struct canvas *c, int x, int y)
{
    static const char *arrow[] = {
        "X          ",
        "XX         ",
        "X#X        ",
        "X##X       ",
        "X###X      ",
        "X####X     ",
        "X#####X    ",
        "X######X   ",
        "X#######X  ",
        "X####XXXX  ",
        "X##X#X     ",
        "X#X X#X    ",
        "XX  X#X    ",
        "X    X#X   ",
        "     X#X   ",
        "      XX   ",
    };
    for (int row = 0; row < 16; row++) {
        for (int col = 0; col < 11; col++) {
            char ch = arrow[row][col];
            if (ch == 'X') {
                canvas_pixel(c, x + col, y + row, 0x00000000u);
            } else if (ch == '#') {
                canvas_pixel(c, x + col, y + row, 0x00ffffffu);
            }
        }
    }
}
