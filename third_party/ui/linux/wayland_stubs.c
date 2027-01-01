// The optional WaylandHost extension remains callable on other desktop hosts
// and on Linux builds without the desktop development headers.
#include <stdint.h>
#ifdef __linux__
#include "ui_linux.h"
#endif

#if !defined(UI_LINUX_HAS_SHELL) || !UI_LINUX_HAS_SHELL
void blood_linux_stage_layer(const void *request, uint64_t count) {
    (void)request; (void)count;
}
uint64_t blood_linux_layer_active(uint64_t handle) {
    (void)handle;
    return 0;
}
uint64_t blood_linux_session_locked(uint64_t handle) { (void)handle; return 0; }
uint64_t blood_linux_session_unlock(uint64_t handle) { (void)handle; return 0; }
uint64_t blood_linux_awake(uint64_t handle, uint32_t on) { (void)handle; (void)on; return 0; }
int32_t blood_linux_drag_fd(uint64_t handle) { (void)handle; return -1; }
uint64_t blood_linux_drag_begin(uint64_t handle, const uint8_t *list, uint64_t len, const uint8_t *rgba, uint64_t rgba_len,
                                uint32_t w, uint32_t h, uint32_t scale, int32_t dx, int32_t dy, uint32_t actions) {
    (void)handle; (void)list; (void)len; (void)rgba; (void)rgba_len; (void)w; (void)h; (void)scale; (void)dx; (void)dy; (void)actions;
    return 0;
}
uint64_t blood_linux_drag_state(uint64_t handle, int64_t *out, uint64_t cap) { (void)handle; (void)out; (void)cap; return 0; }
uint64_t blood_linux_drag_list(uint64_t handle, uint8_t *out, uint64_t cap) { (void)handle; (void)out; (void)cap; return 0; }
uint64_t blood_linux_drag_reply(uint64_t handle, uint32_t want) { (void)handle; (void)want; return 0; }
uint64_t blood_linux_drag_end(uint64_t handle, uint32_t taken) { (void)handle; (void)taken; return 0; }
uint64_t blood_linux_files_write(uint64_t handle, const uint8_t *list, uint64_t len, const uint8_t *text, uint64_t text_len, uint32_t cut) {
    (void)handle; (void)list; (void)len; (void)text; (void)text_len; (void)cut;
    return 0;
}
uint64_t blood_linux_files_read(uint64_t handle, uint8_t *out, uint64_t cap) { (void)handle; (void)out; (void)cap; return 0; }
#endif
