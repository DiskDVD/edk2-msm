/**
 * Placeholder — overwritten by platform_pre_build() from
 * Platform/Asus/sdm632/FdtBlob_compat/zb633kl.dtb during build.sh.
 * Must export gEmbeddedFdtBlob for ModuleEntryPoint / GetFdt fallback.
 */
#include <Uefi.h>

/* Minimal stub so link succeeds if pre_build skipped; real DTB replaces this. */
UINT8 gEmbeddedFdtBlob[64] = {
  0xD0, 0x0D, 0xFE, 0xED, 0x00, 0x00, 0x00, 0x40
};
