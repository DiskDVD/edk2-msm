[Defines]
  VENDOR_NAME                    = ASUS
  PLATFORM_NAME                  = zb633kl
  PLATFORM_GUID                  = 39e872cd-f69b-44f4-9cb1-00a8dedf86b5
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010019
  OUTPUT_DIRECTORY               = Build/$(PLATFORM_NAME)
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = DEBUG|RELEASE
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = Platform/Qualcomm/sdm632/sdm632.fdf
  DEVICE_DXE_FV_COMPONENTS       = Platform/Asus/sdm632/zb633kl.fdf.inc

!include Platform/Qualcomm/sdm632/sdm632.dsc

[BuildOptions.common]
  GCC:*_*_AARCH64_CC_FLAGS = -DENABLE_SIMPLE_INIT -DENABLE_LINUX_SIMPLE_MASS_STORAGE -DPREPI_DEBUG_HALT

[PcdsFixedAtBuild.common]
  gQcomTokenSpaceGuid.PcdMipiFrameBufferWidth|720
  gQcomTokenSpaceGuid.PcdMipiFrameBufferHeight|1520
  # Panel inx6301 is 24bpp in DT (qcom,mdss-dsi-bpp = 0x18); LK leaves MDSS in 24bpp mode.
  # Must match, otherwise SimpleFb/FrameBufferSerialPort write with wrong stride -> horizontal stripes.
  gQcomTokenSpaceGuid.PcdMipiFrameBufferPixelBpp|24
  gQcomTokenSpaceGuid.PcdMipiFrameBufferVisibleWidth|720
  gQcomTokenSpaceGuid.PcdMipiFrameBufferVisibleHeight|1520
  # Dedicated reserved 32 KiB log buffer; isolated to ZB633KL.
  gQcomTokenSpaceGuid.PcdRamLogBase|0x9CCF7000
  gQcomTokenSpaceGuid.PcdRamLogSize|0x00008000

  # Simple Init
  gSimpleInitTokenSpaceGuid.PcdGuiDefaultDPI|288

  gRenegadePkgTokenSpaceGuid.PcdDeviceVendor|"Asus"
  gRenegadePkgTokenSpaceGuid.PcdDeviceProduct|"ZenfoneMaxM2"
  gRenegadePkgTokenSpaceGuid.PcdDeviceCodeName|"ZB633KL"
