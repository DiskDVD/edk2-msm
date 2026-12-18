// Pi.c: Entry point for SEC(Security).

#include <PiPei.h>
#include <Pi/PiBootMode.h>

#include <Library/PrePiLib.h>
#include <Library/PrintLib.h>
#include <Library/PrePiHobListPointerLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/PlatformPrePiLib.h>
#include <Library/BaseLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PeCoffLib.h>

#include <Ppi/GuidedSectionExtraction.h>

#include "Pi.h"

#define IS_XIP()  (((UINT64)FixedPcdGet64 (PcdFdBaseAddress) > mSystemMemoryEnd) ||\
                  ((FixedPcdGet64 (PcdFdBaseAddress) + FixedPcdGet32 (PcdFdSize)) <= FixedPcdGet64 (PcdSystemMemoryBase)))

UINT64  mSystemMemoryEnd = FixedPcdGet64 (PcdSystemMemoryBase) +
                           FixedPcdGet64 (PcdSystemMemorySize) - 1;

VOID EFIAPI ProcessLibraryConstructorList(VOID);

typedef struct {
  UINT64  X[31];
  UINT64  Esr;
  UINT64  Far;
  UINT64  Elr;
  UINT64  Spsr;
  UINT64  CurrentEl;
  UINT64  Vector;
  UINT64  StackPointer;
} PREPI_EXCEPTION_CONTEXT;

/*
 * Called by the emergency AArch64 vector stubs in ModuleEntryPoint.S.
 * This intentionally does not attempt to recover: the register dump must
 * remain on the framebuffer while the CPU is stopped.
 */
VOID
EFIAPI
PrePiExceptionHandler (
  IN PREPI_EXCEPTION_CONTEXT  *Context
  )
{
  DEBUG ((EFI_D_ERROR,
    "\n\n========== PREPI CPU EXCEPTION ==========\n"
    "Vector=%u offset=0x%x CurrentEL=EL%u\n"
    "ESR=0x%016llx EC=0x%x ISS=0x%07x\n"
    "FAR=0x%016llx ELR=0x%016llx SPSR=0x%016llx\n"
    "Interrupted SP=0x%016llx\n",
    (UINT32)Context->Vector,
    (UINT32)(Context->Vector * 0x80),
    (UINT32)(Context->CurrentEl >> 2),
    Context->Esr,
    (UINT32)((Context->Esr >> 26) & 0x3F),
    (UINT32)(Context->Esr & 0x1FFFFFF),
    Context->Far,
    Context->Elr,
    Context->Spsr,
    Context->StackPointer));

  DEBUG ((EFI_D_ERROR,
    "X0=%016llx X1=%016llx X2=%016llx X3=%016llx\n"
    "X4=%016llx X5=%016llx X6=%016llx X7=%016llx\n"
    "X8=%016llx X9=%016llx X10=%016llx X11=%016llx\n"
    "X12=%016llx X13=%016llx X14=%016llx X15=%016llx\n"
    "X16=%016llx X17=%016llx X18=%016llx X19=%016llx\n"
    "X20=%016llx X21=%016llx X22=%016llx X23=%016llx\n"
    "X24=%016llx X25=%016llx X26=%016llx X27=%016llx\n"
    "X28=%016llx X29=%016llx X30=%016llx\n",
    Context->X[0], Context->X[1], Context->X[2], Context->X[3],
    Context->X[4], Context->X[5], Context->X[6], Context->X[7],
    Context->X[8], Context->X[9], Context->X[10], Context->X[11],
    Context->X[12], Context->X[13], Context->X[14], Context->X[15],
    Context->X[16], Context->X[17], Context->X[18], Context->X[19],
    Context->X[20], Context->X[21], Context->X[22], Context->X[23],
    Context->X[24], Context->X[25], Context->X[26], Context->X[27],
    Context->X[28], Context->X[29], Context->X[30]));

  DEBUG ((EFI_D_ERROR,
    "PREPI HALTED: capture ESR/FAR/ELR and power-cycle the device.\n"));
  CpuDeadLoop ();
}


/* Diagnostic builds deliberately stop on fatal PREPI errors so the framebuffer
   retains the failure context instead of rebooting before it can be read. */
STATIC VOID
PrePiFatalStop (
  IN CONST CHAR8  *Stage,
  IN EFI_STATUS   Status
  )
{
  DEBUG ((EFI_D_ERROR,
    "\n\n========== PREPI FATAL ==========\n"
    "Stage: %a\nStatus: %r (0x%llx)\n",
    Stage, Status, (UINT64)Status));
#if defined(PREPI_DEBUG_HALT)
  DEBUG ((EFI_D_ERROR,
    "DEBUG HALT ENABLED: execution is intentionally stopped.\n"
    "Photograph this screen; power-cycle to continue.\n"));
  CpuDeadLoop ();
#else
  ASSERT_EFI_ERROR (Status);
#endif
}


/*
 * The upstream PrePiLib implementation of LoadPeCoffImage() uses ASSERT()
 * for every PE/COFF failure. That bypasses PrePiFatalStop() and hides which
 * operation failed on devices where ASSERT dead-loops or triggers a watchdog.
 *
 * Keep the standard EDK2 load sequence, but report every result and return
 * errors to the platform's fatal-stop handler.
 */
STATIC
EFI_STATUS
PrePiLoadPeCoffImage (
  IN  VOID                  *PeCoffImage,
  OUT EFI_PHYSICAL_ADDRESS  *ImageAddress,
  OUT UINT64                *ImageSize,
  OUT EFI_PHYSICAL_ADDRESS  *EntryPoint
  )
{
  RETURN_STATUS                 PeStatus;
  PE_COFF_LOADER_IMAGE_CONTEXT  ImageContext;
  EFI_PEI_HOB_POINTERS          Hob;
  VOID                          *Buffer;
  UINTN                         Pages;
  UINTN                         AllocationSize;
  UINTN                         HobCount;
  BOOLEAN                       AllocationHobFound;
  UINTN                         ByteIndex;
  UINT64                        AvailableBytes;
  UINT64                        RequiredBytes;

  if ((PeCoffImage == NULL) || (ImageAddress == NULL) ||
      (ImageSize == NULL) || (EntryPoint == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  *ImageAddress = 0;
  *ImageSize    = 0;
  *EntryPoint   = 0;

  ZeroMem (&ImageContext, sizeof (ImageContext));
  ImageContext.Handle    = PeCoffImage;
  ImageContext.ImageRead = PeCoffLoaderImageReadFromMemory;

  DEBUG ((EFI_D_ERROR, "[PECOFF 00] image source=%p first bytes:", PeCoffImage));
  for (ByteIndex = 0; ByteIndex < 16; ByteIndex++) {
    DEBUG ((EFI_D_ERROR, " %02x", ((CONST UINT8 *)PeCoffImage)[ByteIndex]));
  }
  DEBUG ((EFI_D_ERROR, "\n"));

  //
  // 1. Parse and validate the PE/COFF headers.
  //
  DEBUG ((EFI_D_ERROR, "[PECOFF 01] PeCoffLoaderGetImageInfo: enter\n"));
  PeStatus = PeCoffLoaderGetImageInfo (&ImageContext);
  DEBUG ((EFI_D_ERROR,
    "[PECOFF 02] GetImageInfo: status=%r image_error=%u machine=0x%x subsystem=0x%x "
    "preferred_base=0x%llx image_size=0x%llx section_align=0x%x headers=0x%llx "
    "relocs_stripped=%u\n",
    (EFI_STATUS)PeStatus,
    ImageContext.ImageError,
    ImageContext.Machine,
    ImageContext.ImageType,
    (UINT64)ImageContext.ImageAddress,
    ImageContext.ImageSize,
    ImageContext.SectionAlignment,
    (UINT64)ImageContext.SizeOfHeaders,
    ImageContext.RelocationsStripped));
  if (PeStatus != RETURN_SUCCESS) {
    return (EFI_STATUS)PeStatus;
  }

  if (ImageContext.ImageError != IMAGE_ERROR_SUCCESS) {
    DEBUG ((EFI_D_ERROR, "[PECOFF FATAL] GetImageInfo extended error=%u\n",
      ImageContext.ImageError));
    return EFI_LOAD_ERROR;
  }

  if ((ImageContext.ImageSize == 0) ||
      (ImageContext.ImageSize > (UINT64)(MAX_UINTN - EFI_PAGE_MASK))) {
    DEBUG ((EFI_D_ERROR, "[PECOFF FATAL] invalid image size=0x%llx\n",
      ImageContext.ImageSize));
    return EFI_BAD_BUFFER_SIZE;
  }

  Pages = EFI_SIZE_TO_PAGES ((UINTN)ImageContext.ImageSize);
  if ((Pages == 0) || (Pages > (MAX_UINTN / EFI_PAGE_SIZE))) {
    DEBUG ((EFI_D_ERROR, "[PECOFF FATAL] invalid allocation pages=%u\n",
      Pages));
    return EFI_BAD_BUFFER_SIZE;
  }

  AllocationSize = Pages * EFI_PAGE_SIZE;

  //
  // 2. Verify that the PrePi HOB allocator has enough room before allocating.
  //
  Hob.Raw = GetHobList ();
  if (Hob.Raw == NULL) {
    DEBUG ((EFI_D_ERROR, "[PECOFF FATAL] HOB list is NULL before allocation\n"));
    return EFI_NOT_READY;
  }

  if (Hob.HandoffInformationTable->EfiFreeMemoryTop <
      Hob.HandoffInformationTable->EfiFreeMemoryBottom) {
    DEBUG ((EFI_D_ERROR,
      "[PECOFF FATAL] invalid HOB free range bottom=0x%llx top=0x%llx\n",
      Hob.HandoffInformationTable->EfiFreeMemoryBottom,
      Hob.HandoffInformationTable->EfiFreeMemoryTop));
    return EFI_COMPROMISED_DATA;
  }

  AvailableBytes =
    Hob.HandoffInformationTable->EfiFreeMemoryTop -
    Hob.HandoffInformationTable->EfiFreeMemoryBottom;
  /* AllocatePages() may discard up to one page minus one byte to align the top. */
  RequiredBytes = (UINT64)AllocationSize + EFI_PAGE_MASK + sizeof (EFI_HOB_MEMORY_ALLOCATION);

  DEBUG ((EFI_D_ERROR,
    "[PECOFF 03] allocation request pages=0x%x bytes=0x%x "
    "free_bottom=0x%llx free_top=0x%llx available=0x%llx required=0x%llx\n",
    Pages, AllocationSize,
    Hob.HandoffInformationTable->EfiFreeMemoryBottom,
    Hob.HandoffInformationTable->EfiFreeMemoryTop,
    AvailableBytes, RequiredBytes));

  if (AvailableBytes < RequiredBytes) {
    DEBUG ((EFI_D_ERROR, "[PECOFF FATAL] insufficient PrePi free memory\n"));
    return EFI_OUT_OF_RESOURCES;
  }

  //
  // AllocatePages() creates a generic memory-allocation HOB of
  // EfiBootServicesData. Convert that exact HOB to EfiBootServicesCode,
  // matching the upstream AllocateCodePages() behavior.
  //
  DEBUG ((EFI_D_ERROR, "[PECOFF 04] AllocatePages: enter\n"));
  Buffer = AllocatePages (Pages);
  DEBUG ((EFI_D_ERROR, "[PECOFF 05] AllocatePages: returned=%p\n", Buffer));
  if (Buffer == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Hob.Raw = GetFirstHob (EFI_HOB_TYPE_MEMORY_ALLOCATION);
  HobCount = 0;
  AllocationHobFound = FALSE;
  while (Hob.Raw != NULL) {
    HobCount++;
    if (Hob.MemoryAllocation->AllocDescriptor.MemoryBaseAddress ==
        (EFI_PHYSICAL_ADDRESS)(UINTN)Buffer) {
      DEBUG ((EFI_D_ERROR,
        "[PECOFF 06] allocation HOB found base=0x%llx length=0x%llx old_type=%u\n",
        Hob.MemoryAllocation->AllocDescriptor.MemoryBaseAddress,
        Hob.MemoryAllocation->AllocDescriptor.MemoryLength,
        Hob.MemoryAllocation->AllocDescriptor.MemoryType));

      if (Hob.MemoryAllocation->AllocDescriptor.MemoryLength < AllocationSize) {
        DEBUG ((EFI_D_ERROR,
          "[PECOFF FATAL] allocation HOB too small: 0x%llx < 0x%x\n",
          Hob.MemoryAllocation->AllocDescriptor.MemoryLength, AllocationSize));
        return EFI_COMPROMISED_DATA;
      }

      Hob.MemoryAllocation->AllocDescriptor.MemoryType = EfiBootServicesCode;
      AllocationHobFound = TRUE;
      break;
    }

    Hob.Raw = GetNextHob (EFI_HOB_TYPE_MEMORY_ALLOCATION, GET_NEXT_HOB (Hob));
  }

  DEBUG ((EFI_D_ERROR, "[PECOFF 07] allocation HOB lookup: found=%u scanned=%u\n",
    AllocationHobFound, HobCount));
  if (!AllocationHobFound) {
    return EFI_COMPROMISED_DATA;
  }

  //
  // 3. Load the section data into the allocated image buffer.
  //
  ImageContext.ImageAddress = (EFI_PHYSICAL_ADDRESS)(UINTN)Buffer;
  DEBUG ((EFI_D_ERROR,
    "[PECOFF 08] PeCoffLoaderLoadImage: enter dest=0x%llx size=0x%llx\n",
    (UINT64)ImageContext.ImageAddress, ImageContext.ImageSize));
  PeStatus = PeCoffLoaderLoadImage (&ImageContext);
  DEBUG ((EFI_D_ERROR,
    "[PECOFF 09] LoadImage: status=%r image_error=%u entry=0x%llx fixup_size=0x%llx\n",
    (EFI_STATUS)PeStatus, ImageContext.ImageError,
    (UINT64)ImageContext.EntryPoint, (UINT64)ImageContext.FixupDataSize));
  if ((PeStatus != RETURN_SUCCESS) ||
      (ImageContext.ImageError != IMAGE_ERROR_SUCCESS)) {
    return (PeStatus != RETURN_SUCCESS) ? (EFI_STATUS)PeStatus : EFI_LOAD_ERROR;
  }

  //
  // 4. Apply relocations at the allocated destination address.
  //
  DEBUG ((EFI_D_ERROR, "[PECOFF 10] PeCoffLoaderRelocateImage: enter\n"));
  PeStatus = PeCoffLoaderRelocateImage (&ImageContext);
  DEBUG ((EFI_D_ERROR,
    "[PECOFF 11] RelocateImage: status=%r image_error=%u entry=0x%llx\n",
    (EFI_STATUS)PeStatus, ImageContext.ImageError,
    (UINT64)ImageContext.EntryPoint));
  if ((PeStatus != RETURN_SUCCESS) ||
      (ImageContext.ImageError != IMAGE_ERROR_SUCCESS)) {
    return (PeStatus != RETURN_SUCCESS) ? (EFI_STATUS)PeStatus : EFI_LOAD_ERROR;
  }

  if ((ImageContext.EntryPoint < ImageContext.ImageAddress) ||
      ((ImageContext.EntryPoint - ImageContext.ImageAddress) >= ImageContext.ImageSize)) {
    DEBUG ((EFI_D_ERROR,
      "[PECOFF FATAL] entry point outside loaded image: base=0x%llx size=0x%llx entry=0x%llx\n",
      (UINT64)ImageContext.ImageAddress,
      ImageContext.ImageSize,
      (UINT64)ImageContext.EntryPoint));
    return EFI_LOAD_ERROR;
  }

  *ImageAddress = ImageContext.ImageAddress;
  *ImageSize    = ImageContext.ImageSize;
  *EntryPoint   = ImageContext.EntryPoint;

  InvalidateInstructionCacheRange (
    (VOID *)(UINTN)*ImageAddress,
    (UINTN)*ImageSize
    );

  DEBUG ((EFI_D_ERROR,
    "[PECOFF 12] complete: base=0x%llx size=0x%llx entry=0x%llx allocated=0x%x\n",
    (UINT64)*ImageAddress, *ImageSize, (UINT64)*EntryPoint, AllocationSize));

  return EFI_SUCCESS;
}

VOID
PrePiMain(
  IN VOID *StackBase,
  IN UINTN StackSize
  )
{

  EFI_HOB_HANDOFF_INFO_TABLE *HobList;
  EFI_STATUS                  Status;

  UINTN MemoryBase     = 0;
  UINTN MemorySize     = 0;
  UINTN UefiMemoryBase = 0;
  UINTN UefiMemorySize = 0;
  VOID  *PrePiEntryStackBase = StackBase;

  // Architecture-specific initialization
  // Enable Floating Point
  ArmEnableVFP();

  if (ArmReadCurrentEL() == AARCH64_EL2) {
    // Trap General Exceptions. All exceptions that would be routed to EL1 are routed to EL2
    ArmWriteHcr(ARM_HCR_TGE);

    /* Enable Timer access for non-secure EL1 and EL0
       The cnthctl_el2 register bits are architecturally
       UNKNOWN on reset.
       Disable event stream as it is not in use at this stage
    */
    ArmWriteCntHctl(CNTHCTL_EL2_EL1PCTEN | CNTHCTL_EL2_EL1PCEN);
  }

  /* Enable program flow prediction, if supported */
  ArmEnableBranchPrediction();

  // Declare UEFI region
  MemoryBase     = FixedPcdGet32(PcdSystemMemoryBase);
  MemorySize     = FixedPcdGet32(PcdSystemMemorySize);
  UefiMemoryBase = FixedPcdGet32 (PcdUefiMemPoolBase);
  UefiMemorySize = FixedPcdGet32 (PcdUefiMemPoolSize);
  StackBase      = (VOID *)(UefiMemoryBase + UefiMemorySize - StackSize);

  DEBUG ((EFI_D_ERROR,
    "[PREPI MEM] UEFI pool PCD: base=0x%llx size=0x%llx end=0x%llx\n"
    "[PREPI MEM] Entry SEC stack: base=%p size=0x%llx; stack PCD base=0x%x size=0x%x\n"
    "[PREPI MEM] HOB pool-top stack reservation: base=%p size=0x%llx; CurrentEL=0x%llx\n",
    (UINT64)UefiMemoryBase,
    (UINT64)UefiMemorySize,
    (UINT64)(UefiMemoryBase + UefiMemorySize),
    PrePiEntryStackBase,
    (UINT64)StackSize,
    FixedPcdGet32 (PcdPrePiStackBase),
    FixedPcdGet32 (PcdPrePiStackSize),
    StackBase,
    (UINT64)StackSize,
    (UINT64)ArmReadCurrentEL ()));

  if ((UefiMemoryBase + UefiMemorySize) != FixedPcdGet64 (PcdFdBaseAddress)) {
    DEBUG ((EFI_D_ERROR,
      "[PREPI MEM WARNING] UEFI pool end 0x%llx != FD base 0x%llx (gap/overlap=0x%llx)\n",
      (UINT64)(UefiMemoryBase + UefiMemorySize),
      FixedPcdGet64 (PcdFdBaseAddress),
      (UINT64)(FixedPcdGet64 (PcdFdBaseAddress) - (UefiMemoryBase + UefiMemorySize))));
  }

  DEBUG ((EFI_D_INFO | EFI_D_LOAD,
    "UEFI Memory Base = 0x%llx, Size = 0x%llx\n"
    "Stack Base = 0x%llx, Stack Size = 0x%llx\n",
    (UINT64)UefiMemoryBase, (UINT64)UefiMemorySize, (UINT64)StackBase, (UINT64)StackSize));

  // Set up HOB
  HobList = HobConstructor(
      (VOID *)UefiMemoryBase, UefiMemorySize, (VOID *)UefiMemoryBase,
      StackBase);

  PrePeiSetHobList (HobList);

  // Invalidate cache
  InvalidateDataCacheRange(
      (VOID *)(UINTN)PcdGet64(PcdFdBaseAddress), PcdGet32(PcdFdSize));

  // Initialize MMU
  DEBUG ((EFI_D_ERROR, "[PREPI MEM] MemoryPeim: enter\n"));
  Status = MemoryPeim (UefiMemoryBase, UefiMemorySize);
  DEBUG ((EFI_D_ERROR, "[PREPI MEM] MemoryPeim: %r\n", Status));
  if (EFI_ERROR (Status)) {
    PrePiFatalStop ("MemoryPeim", Status);
    return;
  }

  // Add HOBs
  BuildStackHob ((UINTN)StackBase, StackSize);

  // TODO: Call CpuPei as a library
  BuildCpuHob (ArmGetPhysicalAddressBits (), PcdGet8 (PcdPrePiCpuIoSize));

  // Set the Boot Mode
  SetBootMode (BOOT_WITH_DEFAULT_SETTINGS);

  // Initialize Platform HOBs (CpuHob and FvHob)
  DEBUG((EFI_D_ERROR, "[PREPI 01] PlatformPeim: enter\n"));
  Status = PlatformPeim();
  if (EFI_ERROR (Status)) {
    PrePiFatalStop ("PlatformPeim", Status);
    return;
  }
  DEBUG((EFI_D_ERROR, "[PREPI 01] PlatformPeim: OK\n"));

  // Now, the HOB List has been initialized, we can register performance information
  // PERF_START (NULL, "PEI", NULL, StartTimeStamp);

  // SEC phase needs to run library constructors by hand.
  DEBUG((EFI_D_ERROR, "[PREPI 02] Constructors: enter\n"));
  ProcessLibraryConstructorList();
  DEBUG((EFI_D_ERROR, "[PREPI 02] Constructors: returned\n"));

  // Assume the FV that contains the SEC (our code) also contains a compressed FV.
  DEBUG((EFI_D_ERROR, "[PREPI 03] Nested FV discovery: enter\n"));
  DEBUG((EFI_D_ERROR, "[PREPI MAP] FD=0x%llx+0x%x FV=0x%llx+0x%x\n",
         PcdGet64(PcdFdBaseAddress), PcdGet32(PcdFdSize),
         PcdGet64(PcdFvBaseAddress), PcdGet32(PcdFvSize)));

  //
  // Probe the nested-FV search separately from DecompressFirstFv().
  // SDM632 uses a direct, uncompressed FvMain, so EFI_NOT_FOUND is valid
  // only when the FV_IMAGE search itself completed normally.
  //
  DEBUG((EFI_D_ERROR, "[PREPI 03a] About to call FfsAnyFvFindFirstFile(FV_IMAGE)\n"));
  {
    EFI_PEI_FV_HANDLE    NestedVolumeHandle = NULL;
    EFI_PEI_FILE_HANDLE  NestedFileHandle   = NULL;

    DEBUG((EFI_D_ERROR, "[PREPI 03a] FfsAnyFvFindFirstFile(FV_IMAGE): enter\n"));
    Status = FfsAnyFvFindFirstFile (
               EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE,
               &NestedVolumeHandle,
               &NestedFileHandle
               );
    DEBUG((EFI_D_ERROR,
      "[PREPI 03b] FV_IMAGE search returned: %r volume=%p file=%p\n",
      Status, NestedVolumeHandle, NestedFileHandle));

    if (Status == EFI_NOT_FOUND) {
      DEBUG((EFI_D_ERROR,
        "[PREPI 03c] No nested FV_IMAGE; direct FvMain layout is expected\n"));
      Status = EFI_SUCCESS;
    } else if (EFI_ERROR (Status)) {
      PrePiFatalStop ("FV_IMAGE search", Status);
      return;
    } else {
      DEBUG((EFI_D_ERROR,
        "[PREPI 03c] Nested FV_IMAGE found; processing it now\n"));
      DEBUG((EFI_D_ERROR, "[PREPI 03d] DecompressFirstFv: enter\n"));
      Status = DecompressFirstFv();
      DEBUG((EFI_D_ERROR, "[PREPI 03e] DecompressFirstFv returned: %r\n", Status));
      if (EFI_ERROR (Status)) {
        PrePiFatalStop ("DecompressFirstFv", Status);
        return;
      }
    }
  }

  DEBUG((EFI_D_ERROR, "[PREPI 03] Nested FV discovery/decompression: complete\n"));

  // Load the DXE Core and transfer control to it (bisect markers, SDM632 stage-1)
  DEBUG((EFI_D_ERROR, "[PREPI 04] DXE core lookup: enter\n"));
  {
    EFI_PEI_FV_HANDLE     VolumeHandle;
    EFI_PEI_FILE_HANDLE   FileHandle = NULL;
    VOID                 *PeCoffImage;
    EFI_PHYSICAL_ADDRESS  ImageAddress;
    UINT64                ImageSize;
    EFI_PHYSICAL_ADDRESS  EntryPoint;
    EFI_FV_FILE_INFO      FvFileInfo;
    VOID                 *Hob;

    Status = FfsAnyFvFindFirstFile (EFI_FV_FILETYPE_DXE_CORE, &VolumeHandle, &FileHandle);
    DEBUG((EFI_D_ERROR, "[PREPI 04a] FfsAnyFvFindFirstFile(DXE_CORE): %r file=%p volume=%p\n", Status, FileHandle, VolumeHandle));
    if (EFI_ERROR (Status)) {
      PrePiFatalStop ("DXE_CORE lookup", Status);
      return;
    }

    //
    // Validate and dump the DXE Core's top-level FFS section stream before
    // entering the generic PrePi section walker. This catches malformed
    // lengths that otherwise can trap FfsProcessSection() in a silent loop.
    //
    {
      EFI_FFS_FILE_HEADER        *DxeFile;
      EFI_COMMON_SECTION_HEADER  *Section;
      UINT32                     DxeFileSize;
      UINT32                     SectionBytes;
      UINT32                     ParsedBytes;
      UINT32                     SectionLength;
      UINT32                     HeaderBytes;
      UINT32                     OccupiedBytes;
      UINT32                     SectionIndex;

      //
      // Keep the first reads byte-oriented. If the file handle is bad or the
      // FV mapping is wrong, this gives us a marker before touching FFS fields.
      //
      DEBUG((EFI_D_ERROR, "[PREPI 04b.a] DXE file handle raw=%p\n", FileHandle));
      if (((UINTN)FileHandle < (UINTN)PcdGet64 (PcdFvBaseAddress)) ||
          ((UINTN)FileHandle + sizeof (EFI_FFS_FILE_HEADER) >
           (UINTN)PcdGet64 (PcdFvBaseAddress) + PcdGet32 (PcdFvSize))) {
        DEBUG((EFI_D_ERROR, "[PREPI FATAL 04b] DXE file handle outside FV bounds\n"));
        CpuDeadLoop ();
        return;
      }

      //
      // FfsAnyFvFindFirstFile() has already parsed this FFS header to locate
      // EFI_FV_FILETYPE_DXE_CORE. Avoid a second byte-at-a-time dump here:
      // it adds no validation value and can obscure whether the subsequent
      // structured header read or the serial logger is responsible for a halt.
      //
      DEBUG((EFI_D_ERROR, "[PREPI 04b.b] FFS header decode: enter\n"));
      DxeFile = (EFI_FFS_FILE_HEADER *)FileHandle;
      DEBUG((EFI_D_ERROR, "[PREPI 04b.c] FFS header pointer=%p; decoding fields\n", DxeFile));
      DxeFileSize = ((UINT32)DxeFile->Size[0]) |
                    ((UINT32)DxeFile->Size[1] << 8) |
                    ((UINT32)DxeFile->Size[2] << 16);
      DEBUG((EFI_D_ERROR, "[PREPI 04b.0] DXE FFS=%p type=0x%x attrs=0x%x size=0x%x\n",
             DxeFile, DxeFile->Type, DxeFile->Attributes, DxeFileSize));

      if (DxeFileSize < sizeof (EFI_FFS_FILE_HEADER)) {
        DEBUG((EFI_D_ERROR, "[PREPI FATAL 04b] FFS file shorter than header\n"));
        ASSERT (FALSE);
        return;
      }

      Section = (EFI_COMMON_SECTION_HEADER *)(DxeFile + 1);
      SectionBytes = DxeFileSize - sizeof (EFI_FFS_FILE_HEADER);
      ParsedBytes = 0;
      SectionIndex = 0;

      while ((ParsedBytes < SectionBytes) && (SectionIndex < 64)) {
        UINT32 RemainingBytes = SectionBytes - ParsedBytes;

        if (RemainingBytes < sizeof (EFI_COMMON_SECTION_HEADER)) {
          DEBUG((EFI_D_ERROR, "[PREPI FATAL 04b] truncated section header index=%u off=0x%x remain=0x%x\n",
                 SectionIndex, ParsedBytes, RemainingBytes));
          ASSERT (FALSE);
          return;
        }

        HeaderBytes = IS_SECTION2 (Section) ? sizeof (EFI_COMMON_SECTION_HEADER2) : sizeof (EFI_COMMON_SECTION_HEADER);
        if (RemainingBytes < HeaderBytes) {
          DEBUG((EFI_D_ERROR, "[PREPI FATAL 04b] truncated extended header index=%u off=0x%x remain=0x%x\n",
                 SectionIndex, ParsedBytes, RemainingBytes));
          ASSERT (FALSE);
          return;
        }

        SectionLength = IS_SECTION2 (Section) ? SECTION2_SIZE (Section) : SECTION_SIZE (Section);
        DEBUG((EFI_D_ERROR, "[PREPI 04b.1] section[%u] off=0x%x type=0x%x hdr=0x%x len=0x%x\n",
               SectionIndex, ParsedBytes, Section->Type, HeaderBytes, SectionLength));

        if ((SectionLength < HeaderBytes) || (SectionLength > RemainingBytes)) {
          DEBUG((EFI_D_ERROR, "[PREPI FATAL 04b] invalid section[%u] len=0x%x remain=0x%x\n",
                 SectionIndex, SectionLength, RemainingBytes));
          ASSERT (FALSE);
          return;
        }

        if ((Section->Type == EFI_SECTION_COMPRESSION) || (Section->Type == EFI_SECTION_GUID_DEFINED)) {
          DEBUG((EFI_D_ERROR, "[PREPI 04b.2] encapsulated section at index=%u; nested decode follows\n", SectionIndex));
          break;
        }

        OccupiedBytes = (SectionLength + 3) & ~3U;
        if (OccupiedBytes > RemainingBytes) {
          DEBUG((EFI_D_ERROR, "[PREPI FATAL 04b] aligned section exceeds file index=%u\n", SectionIndex));
          ASSERT (FALSE);
          return;
        }

        ParsedBytes += OccupiedBytes;
        Section = (EFI_COMMON_SECTION_HEADER *)((UINT8 *)Section + OccupiedBytes);
        SectionIndex++;
      }

      DEBUG((EFI_D_ERROR, "[PREPI 04b.3] section preflight: parsed=0x%x total=0x%x count=%u\n",
             ParsedBytes, SectionBytes, SectionIndex));
    }

    PeCoffImage = NULL;
    DEBUG((EFI_D_ERROR, "[PREPI 04b.4] calling FfsFindSectionData(PE32)\n"));
    Status = FfsFindSectionData (EFI_SECTION_PE32, FileHandle, &PeCoffImage);
    DEBUG((EFI_D_ERROR, "[PREPI 04b.5] FfsFindSectionData returned: %r image=%p\n", Status, PeCoffImage));
    if (EFI_ERROR (Status) || (PeCoffImage == NULL)) {
      PrePiFatalStop ("FfsFindSectionData(PE32)", EFI_ERROR (Status) ? Status : EFI_NOT_FOUND);
      return;
    }

    DEBUG ((EFI_D_ERROR, "[PREPI 04c.0] LoadPeCoffImage enter: image=%p\n", PeCoffImage));
    Status = PrePiLoadPeCoffImage (PeCoffImage, &ImageAddress, &ImageSize, &EntryPoint);
    DEBUG((EFI_D_ERROR, "[PREPI 04c] LoadPeCoffImage: %r base=0x%llx size=0x%llx entry=0x%llx\n",
           Status, (UINT64)ImageAddress, (UINT64)ImageSize, (UINT64)EntryPoint));
    if (EFI_ERROR (Status)) {
      PrePiFatalStop ("LoadPeCoffImage", Status);
      return;
    }

    Status = FfsGetFileInfo (FileHandle, &FvFileInfo);
    DEBUG((EFI_D_ERROR, "[PREPI 04d] FfsGetFileInfo: %r\n", Status));
    if (EFI_ERROR (Status)) {
      PrePiFatalStop ("FfsGetFileInfo", Status);
      return;
    }
    BuildModuleHob (&FvFileInfo.FileName, ImageAddress,
                    EFI_SIZE_TO_PAGES ((UINTN)ImageSize) * EFI_PAGE_SIZE, EntryPoint);

    Hob = GetHobList ();
    DEBUG((EFI_D_ERROR, "[PREPI 05] Jumping to DXE core: entry=0x%llx HOB=%p\n", (UINT64)EntryPoint, Hob));
    DEBUG((EFI_D_ERROR, "[PREPI 05] DXE core ImageAddress=0x%llx ImageSize=0x%llx\n", (UINT64)ImageAddress, (UINT64)ImageSize));

    // Ensure caches are clean before jumping to DXE core
    InvalidateInstructionCacheRange ((VOID *)(UINTN)ImageAddress, (UINTN)ImageSize);
    WriteBackDataCacheRange ((VOID *)(UINTN)ImageAddress, (UINTN)ImageSize);

    DEBUG((EFI_D_ERROR, "[PREPI 05] Calling DXE core entry point...\n"));
    ((VOID (*)(VOID *))(UINTN)EntryPoint) (Hob);
    DEBUG((EFI_D_ERROR, "[PREPI FATAL 05] DXE core returned unexpectedly\n"));
    ASSERT (FALSE);
  }
  ASSERT_EFI_ERROR (Status);
}

VOID
CEntryPoint(
  IN VOID *StackBase,
  IN UINTN StackSize
  )
{
  // Do platform specific initialization here
  PlatformInitialize();

  // Goto primary Main.
  PrePiMain(StackBase, StackSize);

  // DXE Core should always load and never return
  ASSERT(FALSE);
}

VOID
SecondaryCEntryPoint(
  IN  UINTN  MpId
  )
{
  // We must never get into this function on UniCore system
  ASSERT(FALSE);
}
