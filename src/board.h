#pragma once
// The board being built for, chosen in platformio.ini. Each board header provides
// the Display class, the `board` namespace and BOARD_UPDATE_FILE. Everything else
// in src/ is shared, so a change there reaches every board.
#if defined(BOARD_ES3C28P)
#include "boards/es3c28p.h"
#elif defined(BOARD_CROWPANEL35)
#include "boards/crowpanel35.h"
#else
#error "No board chosen: build with one of the environments in platformio.ini"
#endif
