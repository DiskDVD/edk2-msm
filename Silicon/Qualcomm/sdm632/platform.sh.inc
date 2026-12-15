function platform_build_bootimg(){
	python3 "${ROOTDIR}/tools/mkbootimg.py" \
		--base 0x80000000 \
		--kernel "${WORKSPACE}/uefi-${DEVICE}-kernel" \
		--kernel_offset 0x00008000 \
		--ramdisk ramdisk \
		--ramdisk_offset 0x01000000 \
		--tags_offset 0x00000100 \
		--pagesize 2048 \
		--os_version "${BOOTIMG_OS_VERSION}" \
		--os_patch_level "${BOOTIMG_OS_PATCH_LEVEL}" \
		--header_version "${BOOTIMG_HEADER_VERSION}" \
		-o "${OUTDIR}/boot-${DEVICE}${EXT}.img" \
		||return "$?"
}
