#include <Library/PcdLib.h>
#include <Library/ArmLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/HobLib.h>
#include <Library/SerialPortLib.h>
#include <Library/PrintLib.h>
#include <Library/BaseLib.h>
#include <Library/MemoryMapHelperLib.h>
#include <Library/PlatformPrePiLib.h>

#include "PlatformUtils.h"


VOID InitializeSharedUartBuffers(VOID)
{
  INTN* pFbConPosition = (INTN*)(FixedPcdGet32(PcdMipiFrameBufferAddress) + (FixedPcdGet32(PcdMipiFrameBufferWidth) * 
                                                                              FixedPcdGet32(PcdMipiFrameBufferHeight) * 
                                                                              FixedPcdGet32(PcdMipiFrameBufferPixelBpp) / 8));

  *(pFbConPosition + 0) = 0;
  *(pFbConPosition + 1) = 0;
}

/*
 * RAM debug log ring (SDM632 stage-1, no UART hardware available).
 * 32 KiB ring at 0x9CCF7000..0x9CCFEFFF, the dedicated "Log Buffer"
 * reservation in PlatformMemoryMapLib (not SEC Heap or live UEFI allocations).
 * It may survive warm reset while DRAM retention is maintained; it is not
 * persistent across power loss/cold boot. Recovery extraction is provided
 * by tools/dump-uefi-ramlog.sh. Header: magic, write_pos, total_written, checksum.
 */
#define RAMLOG_BASE   0x9CCF7000UL
#define RAMLOG_SIZE   0x00008000UL
#define RAMLOG_MAGIC  0x3333425AUL /* 'ZB33' */
#define RAMLOG_HEADER_XOR 0xA55A3CC3UL

STATIC UINTN  mRamLogPos   = 0;
STATIC UINTN  mRamLogTotal = 0;
STATIC BOOLEAN mRamLogInit = FALSE;

STATIC VOID
RamLogInit(VOID)
{
  UINT32 *Hdr = (UINT32 *)(UINTN)RAMLOG_BASE;
  UINT32  Check;

  Check = ~(Hdr[0] ^ Hdr[1] ^ Hdr[2] ^ RAMLOG_HEADER_XOR);
  if ((Hdr[0] == RAMLOG_MAGIC) && (Hdr[3] == Check)) {
    mRamLogPos   = Hdr[1] % (RAMLOG_SIZE - 16);
    mRamLogTotal = Hdr[2];
  } else {
    ZeroMem((VOID *)(UINTN)RAMLOG_BASE, RAMLOG_SIZE);
    Hdr[0] = RAMLOG_MAGIC;
    Hdr[1] = 0;
    Hdr[2] = 0;
    Hdr[3] = ~(Hdr[0] ^ Hdr[1] ^ Hdr[2] ^ RAMLOG_HEADER_XOR);
    mRamLogPos = 0;
    mRamLogTotal = 0;
    WriteBackDataCacheRange((VOID *)(UINTN)RAMLOG_BASE, RAMLOG_SIZE);
  }
  mRamLogInit = TRUE;
}

/* NOTE: log bytes themselves are mirrored into this ring by
   FrameBufferSerialPortLib::RamLogMirror() on every SerialPortWrite.
   This file only initializes/clears the ring header at boot. */

/*
 * Read-only SMEM RAM partition table diagnostics, ported from lk2nd's
 * platform/msm_shared/smem_ptable.c for MSM8953/SDM632.
 *
 * MSM_SHARED_BASE is 0x86300000 on the MSM8953 family.  This routine only
 * reports the firmware-provided table; it deliberately does not alter the
 * platform memory map until the device's live table has been validated.
 */
#define SDM632_SMEM_BASE                 0x86300000UL
#define SDM632_SMEM_SIZE                 0x00100000UL
#define SDM632_SMEM_ALLOC_INFO_OFFSET    0x000000D0UL
#define SDM632_SMEM_ALLOC_INFO_SIZE      16U
#define SDM632_SMEM_RAM_PTABLE_ITEM      402U
#define SDM632_SMEM_RAM_PTABLE_MAGIC1    0x9DA5E0A8U
#define SDM632_SMEM_RAM_PTABLE_MAGIC2    0xAF9EC4E2U
#define SDM632_SMEM_RAM_PTABLE_MAX_PARTS 32U
#define SDM632_SMEM_CATEGORY_SDRAM       0xEU
#define SDM632_SMEM_TYPE_SYS_MEMORY      1U

STATIC
UINT32
SmemRead32 (
  IN EFI_PHYSICAL_ADDRESS Address
  )
{
  return MmioRead32 ((UINTN)Address);
}

STATIC
UINT64
SmemRead64 (
  IN EFI_PHYSICAL_ADDRESS Address
  )
{
  UINT64 Low;
  UINT64 High;

  Low  = SmemRead32 (Address);
  High = SmemRead32 (Address + sizeof (UINT32));
  return Low | (High << 32);
}

STATIC
VOID
DumpSmemRamPartitionTable (
  VOID
  )
{
  EFI_PHYSICAL_ADDRESS AllocInfo;
  EFI_PHYSICAL_ADDRESS Table;
  UINT32               Allocated;
  UINT32               Offset;
  UINT32               ItemSize;
  UINT32               BaseExt;
  UINT32               Magic1;
  UINT32               Magic2;
  UINT32               Version;
  UINT32               Count;
  UINT32               HeaderSize;
  UINT32               EntrySize;
  UINT32               Index;
  UINT32               CategoryOffset;
  UINT32               TypeOffset;
  UINT32               StartOffset;
  UINT32               SizeOffset;
  UINT64               TotalSdram;
  UINT64               Start;
  UINT64               Size;
  UINT32               Category;
  UINT32               Type;

  AllocInfo = SDM632_SMEM_BASE + SDM632_SMEM_ALLOC_INFO_OFFSET +
              (SDM632_SMEM_RAM_PTABLE_ITEM * SDM632_SMEM_ALLOC_INFO_SIZE);

  Allocated = SmemRead32 (AllocInfo);
  Offset    = SmemRead32 (AllocInfo + 4);
  ItemSize  = SmemRead32 (AllocInfo + 8);
  BaseExt   = SmemRead32 (AllocInfo + 12);

  DEBUG ((EFI_D_ERROR,
    "[SMEM] base=0x%08x item=%u allocated=%u offset=0x%x size=0x%x base_ext=0x%x\n",
    SDM632_SMEM_BASE, SDM632_SMEM_RAM_PTABLE_ITEM, Allocated, Offset, ItemSize, BaseExt));

  if (Allocated == 0) {
    DEBUG ((EFI_D_ERROR, "[SMEM] RAM partition table is not allocated\n"));
    return;
  }

  if (BaseExt != 0) {
    DEBUG ((EFI_D_ERROR, "[SMEM] external base 0x%x is unsupported; refusing unsafe read\n", BaseExt));
    return;
  }

  if ((Offset >= SDM632_SMEM_SIZE) ||
      (ItemSize < 20) ||
      (ItemSize > (SDM632_SMEM_SIZE - Offset))) {
    DEBUG ((EFI_D_ERROR, "[SMEM] invalid item bounds: offset=0x%x size=0x%x\n", Offset, ItemSize));
    return;
  }

  Table  = SDM632_SMEM_BASE + Offset;
  Magic1 = SmemRead32 (Table);
  Magic2 = SmemRead32 (Table + 4);
  Version = SmemRead32 (Table + 8);
  Count   = SmemRead32 (Table + 16);

  DEBUG ((EFI_D_ERROR,
    "[SMEM] table=0x%08x magic=%08x:%08x version=%u entries=%u\n",
    Table, Magic1, Magic2, Version, Count));

  if ((Magic1 != SDM632_SMEM_RAM_PTABLE_MAGIC1) ||
      (Magic2 != SDM632_SMEM_RAM_PTABLE_MAGIC2)) {
    DEBUG ((EFI_D_ERROR, "[SMEM] invalid RAM partition table magic\n"));
    return;
  }

  if (Count > SDM632_SMEM_RAM_PTABLE_MAX_PARTS) {
    DEBUG ((EFI_D_ERROR, "[SMEM] invalid entry count %u (max %u)\n",
      Count, SDM632_SMEM_RAM_PTABLE_MAX_PARTS));
    return;
  }

  switch (Version) {
    case 0:
      HeaderSize = 20;
      EntrySize = 56;
      StartOffset = 16;
      SizeOffset = 20;
      CategoryOffset = 28;
      TypeOffset = 36;
      break;
    case 1:
      HeaderSize = 24;
      EntrySize = 64;
      StartOffset = 16;
      SizeOffset = 24;
      CategoryOffset = 36;
      TypeOffset = 44;
      break;
    case 2:
      HeaderSize = 24;
      EntrySize = 72;
      StartOffset = 16;
      SizeOffset = 24;
      CategoryOffset = 36;
      TypeOffset = 44;
      break;
    default:
      DEBUG ((EFI_D_ERROR, "[SMEM] unsupported RAM table version %u\n", Version));
      return;
  }

  if ((HeaderSize > ItemSize) ||
      (Count > ((ItemSize - HeaderSize) / EntrySize))) {
    DEBUG ((EFI_D_ERROR,
      "[SMEM] truncated table: header=0x%x entry=0x%x count=%u item=0x%x\n",
      HeaderSize, EntrySize, Count, ItemSize));
    return;
  }

  TotalSdram = 0;
  for (Index = 0; Index < Count; Index++) {
    EFI_PHYSICAL_ADDRESS Entry;

    Entry = Table + HeaderSize + ((EFI_PHYSICAL_ADDRESS)Index * EntrySize);
    if (Version == 0) {
      Start = SmemRead32 (Entry + StartOffset);
      Size  = SmemRead32 (Entry + SizeOffset);
    } else {
      Start = SmemRead64 (Entry + StartOffset);
      Size  = SmemRead64 (Entry + SizeOffset);
    }

    Category = SmemRead32 (Entry + CategoryOffset);
    Type     = SmemRead32 (Entry + TypeOffset);

    DEBUG ((EFI_D_ERROR,
      "[SMEM] part[%u] start=0x%016llx size=0x%016llx category=0x%x type=%u%s\n",
      Index, Start, Size, Category, Type,
      ((Category == SDM632_SMEM_CATEGORY_SDRAM) &&
       (Type == SDM632_SMEM_TYPE_SYS_MEMORY)) ? " [SYSTEM SDRAM]" : ""));

    if ((Category == SDM632_SMEM_CATEGORY_SDRAM) &&
        (Type == SDM632_SMEM_TYPE_SYS_MEMORY) &&
        (Size != 0) && (Start <= MAX_UINT64 - Size)) {
      TotalSdram += Size;
    }
  }

  DEBUG ((EFI_D_ERROR,
    "[SMEM] usable SDRAM total=0x%016llx bytes (%llu MiB)\n",
    TotalSdram, TotalSdram / 1024 / 1024));
}

VOID UartInit(VOID)
{
  SerialPortInitialize();

  RamLogInit();
  DumpSmemRamPartitionTable();
  InitializeSharedUartBuffers();

  DEBUG((EFI_D_ERROR, "\n[PREPI 00] Renegade Project edk2-msm (AArch64)\n"));
  DEBUG(
      (EFI_D_INFO, "Firmware version %s built %a %a\n\n",
       (CHAR16 *)PcdGetPtr(PcdFirmwareVersionString), __TIME__, __DATE__));
  DEBUG((EFI_D_ERROR, "[PREPI LOG] RAM log ring at 0x%x size 0x%x\n", RAMLOG_BASE, RAMLOG_SIZE));
}

VOID PlatformInitialize()
{
  UartInit();

  // Disable APSS Watchdog (lk2nd/ABL may leave it running)
  // APSS_WDT_BASE = 0x17980000, APSS_WDT_ENABLE_OFFSET = 0x8
  MmioWrite32(0x17980008, 0);

  DEBUG((EFI_D_ERROR, "[PREPI] Watchdog disabled\\n"));
}
