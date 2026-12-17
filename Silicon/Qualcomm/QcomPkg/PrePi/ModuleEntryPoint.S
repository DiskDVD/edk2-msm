#include <Library/PcdLib.h>
#include <AsmMacroIoLibV8.h>
#include <Chipset/AArch64.h>

.text
.align 3

.set CTRL_SPAN_BIT, (1 << 23)

GCC_ASM_IMPORT (CEntryPoint)
GCC_ASM_IMPORT (PrePiExceptionHandler)
GCC_ASM_IMPORT (SecondaryCEntryPoint)

GCC_ASM_IMPORT (ArmEnableInstructionCache)
GCC_ASM_IMPORT (ArmEnableDataCache)
GCC_ASM_IMPORT (ArmInvalidateTlb)

GCC_ASM_EXPORT (_ModuleEntryPoint)
GCC_ASM_EXPORT (PrePiExceptionVectorTable)
GCC_ASM_EXPORT (SecondaryCpuEntry)

.global _StackBase
.global _StackSize

_StackBase:
  .quad FixedPcdGet32(PcdPrePiStackBase)

_StackSize:
  .quad FixedPcdGet32(PcdPrePiStackSize)


/*
 * Emergency AArch64 exception vectors for the SEC/PrePi phase.
 * Each architectural slot is 128 bytes; the complete table is 2 KiB aligned.
 * Save the original x16 before using it to pass the vector number.
 */
.align 11
PrePiExceptionVectorTable:
  .macro PREPI_VECTOR_SLOT number
    sub   sp, sp, #16
    str   x16, [sp]
    mov   x16, #\number
    b     PrePiExceptionEntry
    .space 112
  .endm

  PREPI_VECTOR_SLOT 0   /* Current EL, SP0, synchronous */
  PREPI_VECTOR_SLOT 1   /* Current EL, SP0, IRQ */
  PREPI_VECTOR_SLOT 2   /* Current EL, SP0, FIQ */
  PREPI_VECTOR_SLOT 3   /* Current EL, SP0, SError */
  PREPI_VECTOR_SLOT 4   /* Current EL, SPx, synchronous */
  PREPI_VECTOR_SLOT 5   /* Current EL, SPx, IRQ */
  PREPI_VECTOR_SLOT 6   /* Current EL, SPx, FIQ */
  PREPI_VECTOR_SLOT 7   /* Current EL, SPx, SError */
  PREPI_VECTOR_SLOT 8   /* Lower EL, AArch64, synchronous */
  PREPI_VECTOR_SLOT 9   /* Lower EL, AArch64, IRQ */
  PREPI_VECTOR_SLOT 10  /* Lower EL, AArch64, FIQ */
  PREPI_VECTOR_SLOT 11  /* Lower EL, AArch64, SError */
  PREPI_VECTOR_SLOT 12  /* Lower EL, AArch32, synchronous */
  PREPI_VECTOR_SLOT 13  /* Lower EL, AArch32, IRQ */
  PREPI_VECTOR_SLOT 14  /* Lower EL, AArch32, FIQ */
  PREPI_VECTOR_SLOT 15  /* Lower EL, AArch32, SError */
  .purgem PREPI_VECTOR_SLOT

/*
 * Context layout must match PREPI_EXCEPTION_CONTEXT in Pi.c:
 * X[0..30], ESR, FAR, ELR, SPSR, CurrentEL, Vector, interrupted SP.
 */
PrePiExceptionEntry:
  sub   sp, sp, #320
  stp   x0,  x1,  [sp, #0]
  stp   x2,  x3,  [sp, #16]
  stp   x4,  x5,  [sp, #32]
  stp   x6,  x7,  [sp, #48]
  stp   x8,  x9,  [sp, #64]
  stp   x10, x11, [sp, #80]
  stp   x12, x13, [sp, #96]
  stp   x14, x15, [sp, #112]
  ldr   x9, [sp, #320]       /* Original x16 saved by vector slot */
  str   x9, [sp, #128]
  str   x16, [sp, #288]      /* Vector number from the slot */
  stp   x17, x18, [sp, #136]
  stp   x19, x20, [sp, #152]
  stp   x21, x22, [sp, #168]
  stp   x23, x24, [sp, #184]
  stp   x25, x26, [sp, #200]
  stp   x27, x28, [sp, #216]
  stp   x29, x30, [sp, #232]

  add   x9, sp, #336
  str   x9, [sp, #296]       /* Interrupted SP */
  mov   x16, sp
  mrs   x9, CurrentEL
  str   x9, [x16, #280]
  /* Capture exception syndrome registers at the current exception level. */
  cmp   x9, #4
  b.eq  1f
  cmp   x9, #8
  b.eq  2f
  cmp   x9, #12
  b.eq  3f
  /* Unknown EL: retain zeroed system fields and report the context. */
  mov   x10, xzr
  mov   x11, xzr
  mov   x12, xzr
  mov   x13, xzr
  b     4f
1:
  mrs   x10, esr_el1
  mrs   x11, far_el1
  mrs   x12, elr_el1
  mrs   x13, spsr_el1
  b     4f
2:
  mrs   x10, esr_el2
  mrs   x11, far_el2
  mrs   x12, elr_el2
  mrs   x13, spsr_el2
  b     4f
3:
  mrs   x10, esr_el3
  mrs   x11, far_el3
  mrs   x12, elr_el3
  mrs   x13, spsr_el3
4:
  str   x10, [sp, #248]
  str   x11, [sp, #256]
  str   x12, [sp, #264]
  str   x13, [sp, #272]

  mov   x0, sp
  bl    PrePiExceptionHandler

5:
  wfe
  b     5b

_ModuleEntryPoint:
  /* ABL on SDM632 often leaves x0=0. Use embedded DTB if x0 is NULL or not an FDT. */
  cbz  x0, use_embedded_fdt
  ldr  w11, [x0]
  movz w12, #0x0DD0
  movk w12, #0xEDFE, lsl #16
  cmp  w11, w12
  b.eq save_fdt_ptr
use_embedded_fdt:
  /* gEmbeddedFdtBlob provided by PlatformPrePiLib/EmbeddedFdtData.c */
  adrp x0, gEmbeddedFdtBlob
  add  x0, x0, :lo12:gEmbeddedFdtBlob
save_fdt_ptr:
  mov x10, FixedPcdGet64 (PcdDeviceTreeStore)
  str x0, [x10]

  mov x0, #0
  mov x1, #0

  /* First ensure all interrupts are disabled */
  bl ASM_PFX(ArmDisableInterrupts)

  /* Ensure that the MMU and caches are off */
  bl ASM_PFX(ArmDisableCachesAndMmu)

  /* Invalide I-Cache */
  bl ASM_PFX(ArmInvalidateInstructionCache)

  /* Invalidate TLB */
  bl ASM_PFX(ArmInvalidateTlb)

  mrs x0, sctlr_el1
  orr x0, x0, #CTRL_SPAN_BIT
  msr sctlr_el1, x0

_SetupExceptionVector:
  /* Install the real, 2 KiB-aligned AArch64 vector table in this SEC image. */
  ldr x0, =PrePiExceptionVectorTable
  bl ArmWriteVBar

  mrs     x4, mpidr_el1
  and     x4, x4, #0xFFFF
  lsr     x4, x4, #8
  cbnz    x4, SecondaryCpuEntry

_DonNotTrap_VFP_SIMD:
  mrs x0, CPACR_EL1
  /* Bit 20 and 21 */
  orr x0, x0, #0x300000
  msr CPACR_EL1, x0
  isb sy

_SetupPrimaryCoreStack:
  ldr x0, _StackBase     /* Stack base arg0 */
  ldr x1, _StackSize     /* Stack size arg1 */

  /* Zero Init stack */
  add x2, x0, x1         /* End of Stack */
  mov x3, x0             /* Stack Base */

  mov v4.d[0], xzr
  mov v4.d[1], xzr
  mov v5.16b, v4.16b
  mov v6.16b, v4.16b
  mov v7.16b, v4.16b

_ClearStack:
  /* Assumes StackBase is 128-bit aligned, StackSize is a multiple of 64B */
  st4   {v4.16b, v5.16b, v6.16b, v7.16b}, [x3], #64  /* Fill every 64 bytes */
  cmp   x3, x2                                   /* Compare Size */
  b.lt  _ClearStack

  add sp, x2, xzr                                /* Initalize SP */

_EnableCache:
  bl ArmInvalidateDataCache
  bl ASM_PFX(ArmEnableInstructionCache)
  bl ASM_PFX(ArmEnableDataCache)

_PrepareArguments:
  /* x0 = _StackBase and x1 = _StackSize */
  ldr x0, _StackBase     /* Stack base arg0 */
  ldr x1, _StackSize     /* Stack size arg1 */

  bl CEntryPoint

.align 3
dead:
  b dead                      /* We should never get here */

SecondaryCpuEntry:
  /* Keep the incoming index */
  mov x19, x4

  mov x5, #0x8
  sub x4, x5, x4

  ubfiz x2, x4, #15, #8

_SetupSecondaryCoreStack:
  ldr x3, _StackBase     /* Stack base arg0 */

  add x2, x3, x2
  sub x3, x2, #0x8000    /* Stack size arg1 */

  mov x4, xzr
  mov x5, xzr

_ClearStackSecondary:
  /* Assumes StackBase is 128-bit aligned, StackSize is a multiple of 16B */
  stp     x4, x5, [x3], #16
  cmp     x3, x2                                   /* Compare Size */
  b.lt    _ClearStackSecondary

  add sp, x2, xzr                                  /* Initalize SP */

  bl ArmInvalidateDataCache

  /* Enter MpPark spin */
  mov x0, x19
  bl SecondaryCEntryPoint

secondarydead:
  wfe
  b secondarydead                      /* We should never get here */
