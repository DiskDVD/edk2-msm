/** MsPlatformDevicesLib stub for SDM632 (ZB633KL). Stage-1: sdm660 impl needs proprietary
    ChipInfo/SMEM/Clock protocols absent on SDM632. Keep interface only; ACPI patching comes
    with the Windows/DSDT stage. **/
#include <Uefi.h>
#include <Library/DebugLib.h>
#include <Library/MsPlatformDevicesLib.h>

VOID
EFIAPI
PlatformSetup(VOID)
{
  DEBUG((EFI_D_INFO, "MsPlatformDevicesLib: SDM632 stage-1 stub\n"));
}
