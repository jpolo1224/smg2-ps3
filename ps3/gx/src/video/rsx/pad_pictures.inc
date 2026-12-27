/* Where the game's pictures show buttons: marks of a few bytes of each, and places; nothing of the pictures.
 * Which button, how, x, y, width, height */
static const PadPlace k_places[] = {
    {WII_A, 0, 41, 5, 28, 28},
    {WII_B, 0, 78, 5, 28, 28},
    {WII_C, 0, 4, 41, 28, 28},
    {WII_SHAKE, 0, 4, 77, 28, 28},
    {WII_MINUS, 0, 4, 41, 28, 28},
    {WII_PLUS, 0, 41, 41, 28, 28},
    {WII_Z, 0, 78, 41, 28, 28},
    {WII_A, 1, 4, 4, 40, 40},
    {WII_A, 0, 2, 2, 36, 36},
    {WII_A, 0, 1, 1, 22, 22},
    {WII_B, 0, 1, 1, 22, 22},
};
/* mark, format, width, height, first place, how many */
static const PadSheet k_sheets[] = {
    {0xE95C146Bu, 5, 128, 256, 0, 4},
    {0x0FEE9193u, 5, 128, 256, 4, 3},
    {0xE468767Bu, 2, 48, 48, 7, 1},
    {0x2E519E87u, 2, 40, 40, 8, 1},
    {0x3CE2F7C8u, 5, 24, 24, 9, 1},
    {0x6A381E5Bu, 5, 24, 24, 10, 1},
};
