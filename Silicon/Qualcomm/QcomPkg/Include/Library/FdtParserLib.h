/** @file
 *
 * Device Tree Parse Library
 *
 * Copyright (c) 2021, BigfootACA <bigfoot@classfun.cn>
 *
 **/

#ifndef _FDT_PARSER_LIB
#define _FDT_PARSER_LIB
#include <Uefi.h>
#include <Library/DebugLib.h>
#include <Library/PrintLib.h>
#include <Library/BaseMemoryLib.h>
#include <KernelFdt.h>
#include <fdtparser.h>
#include <param.h>
#include <keyval.h>

STATIC
inline
fdt*
EFIAPI
GetFdt(VOID)
{
  EFI_PHYSICAL_ADDRESS FdtAddress;
  #ifndef FDT_DIRECT
  EFI_STATUS          Status;
  KERNEL_FDT_PROTOCOL *Fdt;

  Status = gBS->LocateProtocol (
    &gKernelFdtProtocolGuid,
    NULL,
    (VOID**)&Fdt
    );
  if (EFI_ERROR (Status)) {
    DEBUG((EFI_D_ERROR, "Locate Kernel Fdt Protocol failed: %r\n", Status));
    return NULL;
  }
  if (Fdt == NULL || Fdt->Fdt == NULL) {
    DEBUG((EFI_D_ERROR, "Invalid Device Tree\n"));
    return NULL;
  }
  FdtAddress = (EFI_PHYSICAL_ADDRESS)Fdt->Fdt;
  #else
  FdtAddress = *(EFI_PHYSICAL_ADDRESS*)FixedPcdGet64 (PcdDeviceTreeStore);

  /* Valid FDT: in DRAM and magic 0xd00dfeed (LE word 0xedfe0dd0). */
  if (FdtAddress < PcdGet64(PcdSystemMemoryBase) ||
      FdtAddress == 0 ||
      *((volatile UINT32 *)(UINTN)FdtAddress) != 0xEDFE0DD0)
  {
    DEBUG((EFI_D_ERROR, "Invalid Device Tree Address 0x%lx, trying embedded\n", FdtAddress));
    {
      extern UINT8 gEmbeddedFdtBlob[];
      FdtAddress = (EFI_PHYSICAL_ADDRESS)(UINTN)gEmbeddedFdtBlob;
    }
    if (*((volatile UINT32 *)(UINTN)FdtAddress) != 0xEDFE0DD0) {
      DEBUG((EFI_D_ERROR, "Embedded FDT magic bad, scanning RAM\n"));
      FdtAddress = 0;
      {
        EFI_PHYSICAL_ADDRESS p;
        for (p = 0x80000000UL; p < 0x82000000UL; p += 4) {
          if (*((volatile UINT32 *)(UINTN)p) == 0xEDFE0DD0) {
            UINT32 Sz = *((volatile UINT32 *)(UINTN)(p + 4));
            /* totalsize is big-endian in FDT */
            Sz = ((Sz & 0xFF) << 24) | ((Sz & 0xFF00) << 8) |
                 ((Sz & 0xFF0000) >> 8) | ((Sz >> 24) & 0xFF);
            if (Sz > 256 && Sz < 0x100000) {
              FdtAddress = p;
              break;
            }
          }
        }
      }
      if (FdtAddress == 0) {
        DEBUG((EFI_D_ERROR, "No usable FDT found\n"));
        return NULL;
      }
    }
  }
  #endif

  DEBUG((EFI_D_INFO, "Device Tree Address: 0x%016lx\n", FdtAddress));
  return get_fdt_from_pointer ((VOID*)(UINTN)FdtAddress);
}

STATIC
inline
VOID
EFIAPI
CmdlineDumpItemDebug(IN UINTN Level, IN CHAR8 *Prefix, IN keyval *Item)
{
	if (Item == NULL) return;
	DEBUG((
		Level,
		"%aKey = \"%a\", Value = \"%a\"\n",
		(Prefix != NULL ? Prefix : ""),
		Item->key, Item->value
	));
}

STATIC
inline
VOID
EFIAPI
CmdlineDumpItemsDebug(IN UINTN Level, IN CHAR8 *Prefix, IN keyval **Items)
{
	CHAR8 String[256];
	if (Items == NULL) return;
	KVARR_FOREACH (Items, Item, Index) {
		ZeroMem(String, sizeof (String));
		AsciiSPrint(
			String, sizeof (String), "%aItem %d: ",
			(Prefix != NULL ? Prefix : ""), Index + 1
		);
		CmdlineDumpItemDebug(Level, String, Item);
	}
}

#endif
