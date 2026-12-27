// The link-only FreeRTOS probe has static C++ objects but no CRT startup.
// Supply just the termination hooks normally provided by crtbegin and crti.
extern "C" {
void* __dso_handle = &__dso_handle;
void _fini() {
}
}
