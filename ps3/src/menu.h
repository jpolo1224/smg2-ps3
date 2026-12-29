// The port's own settings (Select + Start) and the menu they are in. Closed, it costs nothing.
#pragma once
enum Set { S_LANGUAGE, S_VOLUME, S_CROSS, S_CIRCLE, S_SQUARE, S_TRIANGLE, S_L1, S_R1, S_L2, S_R2, S_POINTER, S_POINTER_TURNED, S_DEAD, S_RUMBLE, S_RUMBLE_SIZE, S_HD, S_MOVE, S_COUNT };
enum Act { ACT_NONE, ACT_A, ACT_B, ACT_Z, ACT_C, ACT_SHAKE };
extern int set[S_COUNT];
void settings_load();
int settings_language();  // as the game's console counts them: 1 English, 3 French, 4 Spanish
enum { M_UP = 1, M_DOWN = 2, M_LEFT = 4, M_RIGHT = 8, M_OK = 16, M_BACK = 32, M_PREV = 64, M_NEXT = 128, M_OPEN = 256 };
extern bool menu_open;
void menu_input(unsigned held);  // once a refresh, by the thread that reads the controller; it also draws the menu up
void menu_play();                // by the graphics thread, before a finished picture is copied out
