################################################################################
# Automatically-generated file. Do not edit!
################################################################################

SHELL = cmd.exe

# Each subdirectory must supply rules for building sources it contributes
build-751921201: ../collector.syscfg
	@echo 'Building file: "$<"'
	@echo 'Invoking: SysConfig'
	"C:/ti/ccstheia151/ccs/utils/sysconfig_1.21.1/sysconfig_cli.bat" --script "C:/Users/hbhag/workspace_ccstheia/collector_CC1352P_2_LAUNCHXL_freertos_ticlang/collector.syscfg" -o "syscfg" -s "C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/.metadata/product.json" --compiler ticlang
	@echo 'Finished building: "$<"'
	@echo ' '

syscfg/ti_154stack_config.h: build-751921201 ../collector.syscfg
syscfg/ti_154stack_features.h: build-751921201
syscfg/ti_devices_config.c: build-751921201
syscfg/ti_radio_config.c: build-751921201
syscfg/ti_radio_config.h: build-751921201
syscfg/ti_drivers_config.c: build-751921201
syscfg/ti_drivers_config.h: build-751921201
syscfg/ti_utils_build_linker.cmd.genlibs: build-751921201
syscfg/ti_utils_build_linker.cmd.genmap: build-751921201
syscfg/ti_utils_build_compiler.opt: build-751921201
syscfg/syscfg_c.rov.xs: build-751921201
syscfg/FreeRTOSConfig.h: build-751921201
syscfg/ti_freertos_config.c: build-751921201
syscfg/ti_freertos_portable_config.c: build-751921201
syscfg: build-751921201

syscfg/%.o: ./syscfg/%.c $(GEN_OPTS) | $(GEN_FILES) $(GEN_MISC_FILES)
	@echo 'Building file: "$<"'
	@echo 'Invoking: Arm Compiler'
	"C:/ti/ti_cgt_arm_llvm_3.2.2.LTS/bin/tiarmclang.exe" -c @"C:/Users/hbhag/workspace_ccstheia/collector_CC1352P_2_LAUNCHXL_freertos_ticlang/application/defines/collector.opt"  -mcpu=cortex-m4 -mfloat-abi=hard -mfpu=fpv4-sp-d16 -mlittle-endian -mthumb -Oz -I"C:/Users/hbhag/workspace_ccstheia/collector_CC1352P_2_LAUNCHXL_freertos_ticlang" -I"C:/Users/hbhag/workspace_ccstheia/collector_CC1352P_2_LAUNCHXL_freertos_ticlang/Release" -I"C:/Users/hbhag/workspace_ccstheia/collector_CC1352P_2_LAUNCHXL_freertos_ticlang/application/collector" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/common/osal_port" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/low_level/cc13xx" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/apps/collector" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/common/nv" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/common/cui" -I"C:/Users/hbhag/workspace_ccstheia/collector_CC1352P_2_LAUNCHXL_freertos_ticlang/application" -I"C:/Users/hbhag/workspace_ccstheia/collector_CC1352P_2_LAUNCHXL_freertos_ticlang/software_stack/ti15_4stack/osal" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/apps" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/common" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/common/boards" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/common/util" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/common/inc" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/common/stack/src" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/common/stack/tirtos/inc" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/common/heapmgr" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/services/saddr" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/services/sdata" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/hal/crypto" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/hal/platform" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/hal/rf" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/fh" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/high_level" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/inc" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/rom" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/inc/cc13xx" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/ti154stack/tracer" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/devices/cc13x2_cc26x2" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/devices/cc13x2_cc26x2/driverlib" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/devices/cc13x2_cc26x2/inc" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/ti/posix/ticlang" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/kernel/freertos" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/third_party/freertos/include" -I"C:/ti/simplelink_cc13xx_cc26xx_sdk_8_32_00_07/source/third_party/freertos/portable/GCC/ARM_CM4F" -DTIMAC_ROM_IMAGE_BUILD -DBoard_EXCLUDE_NVS_EXTERNAL_FLASH -DFREERTOS_SUPPORT -DFREERTOS -DCUI_DISABLE -gdwarf-3 -fdiagnostics-show-option -fshort-enums -munaligned-access -funsigned-char -fcommon -ffunction-sections -fno-strict-aliasing -march=armv7e-m -MMD -MP -MF"syscfg/$(basename $(<F)).d_raw" -MT"$(@)" -I"C:/Users/hbhag/workspace_ccstheia/collector_CC1352P_2_LAUNCHXL_freertos_ticlang/Release/syscfg" -std=gnu9x $(GEN_OPTS__FLAG) -o"$@" "$<"
	@echo 'Finished building: "$<"'
	@echo ' '


