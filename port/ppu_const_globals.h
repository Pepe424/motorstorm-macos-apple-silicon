#pragma once
// Read-only views of runtime globals that are fixed before any lifted code
// runs (vm_base at VM allocation, vm_inline_ok in a static initializer,
// ppu_hle_inject_base at load). A guest store through a may_alias pointer
// otherwise forces Clang to reload all three after every store.
#include <cstdint>
#if defined(__APPLE__) && defined(__cplusplus)
extern "C" uint8_t* const ms_vm_base_c __asm__("_vm_base");
extern "C" const int ms_vm_inline_ok_c __asm__("_vm_inline_ok");
extern "C" const uint32_t ms_hle_inject_c __asm__("_ppu_hle_inject_base");
extern "C" const int ms_store_inline_ok_c __asm__("_vm_store_inline_ok");
#define MS_VM_BASE ms_vm_base_c
#define MS_VM_INLINE_OK ms_vm_inline_ok_c
#define MS_HLE_INJECT ms_hle_inject_c
#else
#define MS_VM_BASE vm_base
#define MS_VM_INLINE_OK vm_inline_ok
#define MS_HLE_INJECT ppu_hle_inject_base
#endif
