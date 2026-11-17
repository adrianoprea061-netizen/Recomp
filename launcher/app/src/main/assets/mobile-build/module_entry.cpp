#include <cstdint>

// Exported stable entry points used by the Android loader.
extern void rt_register_all();

extern "C" __attribute__((visibility("default"))) uint32_t armrecomp_module_abi() {
    return 1u;
}

extern "C" __attribute__((visibility("default"))) void armrecomp_module_register() {
    rt_register_all();
}
