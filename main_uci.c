#include "engine/zobrist.h"
#include "engine/tt.h"
#include "engine/uci.h"

// Headless entry point: no Raylib, no UI. Used by the Python layer.
int main(void) {
    Zobrist_Init();
    TT_Init(64);
    UCI_Loop();
    TT_Free();
    return 0;
}