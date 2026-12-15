#include <Library/PcdLib.h>
#include <Library/ArmLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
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
 * 64 KiB ring at 0x9CC00000..0x9CC0FFFF inside the "SEC Heap" region
 * reserved in PlatformMemoryMapLib. Survives reboot (DRAM not cleared
 * by ABL) and can be dumped from Android via root:
 *   adb shell "su -c 'dd if=/dev/mem bs=1 skip=\$((0x9CC00000)) count=65536'"
 * Layout: [UINT32 magic='ZB33'][UINT32 write_pos][UINT32 total_written][bytes...]
 */
#define RAMLOG_BASE   0x9CC00000UL
#define RAMLOG_SIZE   0x00010000UL
#define RAMLOG_MAGIC  0x3333425AUL /* 'ZB33' */

STATIC UINTN  mRamLogPos   = 0;
STATIC UINTN  mRamLogTotal = 0;
STATIC BOOLEAN mRamLogInit = FALSE;

STATIC VOID
RamLogInit(VOID)
{
  UINT32 *Hdr = (UINT32 *)(UINTN)RAMLOG_BASE;
  if (Hdr[0] == RAMLOG_MAGIC) {
    mRamLogPos   = Hdr[1] % (RAMLOG_SIZE - 16);
    mRamLogTotal = Hdr[2];
  } else {
    ZeroMem((VOID *)(UINTN)RAMLOG_BASE, RAMLOG_SIZE);
    Hdr[0] = RAMLOG_MAGIC;
    Hdr[1] = 0;
    Hdr[2] = 0;
    mRamLogPos = 0;
    mRamLogTotal = 0;
  }
  mRamLogInit = TRUE;
}

STATIC VOID
RamLogWrite(IN CONST CHAR8 *Str, IN UINTN Len)
{
  CHAR8 *Ring;
  UINTN  Off;

  if (!mRamLogInit) {
    return;
  }
  Ring = (CHAR8 *)(UINTN)(RAMLOG_BASE + 16);
  Off  = mRamLogPos;
  for (UINTN i = 0; i < Len; i++) {
    Ring[Off] = Str[i];
    Off = (Off + 1) % (RAMLOG_SIZE - 16);
  }
  mRamLogPos    = Off;
  mRamLogTotal += Len;
  ((UINT32 *)(UINTN)RAMLOG_BASE)[1] = (UINT32)mRamLogPos;
  ((UINT32 *)(UINTN)RAMLOG_BASE)[2] = (UINT32)mRamLogTotal;
}

VOID UartInit(VOID)
{
  SerialPortInitialize();

  RamLogInit();
  InitializeSharedUartBuffers();

  DEBUG((EFI_D_INFO, "\nRenegade Project edk2-msm (AArch64)\n"));
  DEBUG(
      (EFI_D_INFO, "Firmware version %s built %a %a\n\n",
       (CHAR16 *)PcdGetPtr(PcdFirmwareVersionString), __TIME__, __DATE__));
  DEBUG((EFI_D_INFO, "SDM632 RamLog ring at 0x%x size 0x%x\n", RAMLOG_BASE, RAMLOG_SIZE));
}

VOID PlatformInitialize()
{
  UartInit();
}
