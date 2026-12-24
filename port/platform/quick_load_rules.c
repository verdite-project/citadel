/* Where a quick load is taken (port/include/port/quick_load_rules.h) */
#include "port/quick_load_rules.h"

PortQuickLoadStep port_quick_load_step(const PortQuickLoadView *view) {
    if (view->card_writing) {
        return PORT_QUICK_LOAD_HOLD_CARD;
    }
    if (view->start == PORT_START_COMING) {
        return PORT_QUICK_LOAD_HOLD_START;
    }
    if (!view->exact_tried) {
        return PORT_QUICK_LOAD_EXACT;
    }
    return view->start == PORT_START_READY ? PORT_QUICK_LOAD_FROM_START : PORT_QUICK_LOAD_ASK_GAME;
}
