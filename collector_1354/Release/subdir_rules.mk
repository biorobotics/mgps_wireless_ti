################################################################################
# Automatically-generated file. Do not edit!
################################################################################

SHELL = cmd.exe

# Each subdirectory must supply rules for building sources it contributes
build-1803853760: ../collector.syscfg
	@echo 'SysConfig - building file: "$<"'
	"C:/ti/sysconfig_1.21.1/sysconfig_cli.bat" -s "C:/ti/simplelink_cc13xx_cc26xx_sdk_8_33_00_16/.metadata/product.json" --script "C:/Users/hbhag/workspace_ccstheia/collector_1354/collector.syscfg" -o "syscfg" --compiler ticlang
	@echo 'Finished building: "$<"'
	@echo ' '

syscfg/ti_154stack_config.h: build-1803853760 ../collector.syscfg
syscfg/ti_154stack_features.h: build-1803853760
syscfg/ti_devices_config.c: build-1803853760
syscfg/ti_radio_config.c: build-1803853760
syscfg/ti_radio_config.h: build-1803853760
syscfg/ti_drivers_config.c: build-1803853760
syscfg/ti_drivers_config.h: build-1803853760
syscfg/ti_utils_build_linker.cmd.genlibs: build-1803853760
syscfg/ti_utils_build_linker.cmd.genmap: build-1803853760
syscfg/ti_utils_build_compiler.opt: build-1803853760
syscfg/syscfg_c.rov.xs: build-1803853760
syscfg/FreeRTOSConfig.h: build-1803853760
syscfg/ti_freertos_config.c: build-1803853760
syscfg/ti_freertos_portable_config.c: build-1803853760
syscfg: build-1803853760

syscfg/%.o: ./syscfg/%.c $(GEN_OPTS) | $(GEN_FILES) $(GEN_MISC_FILES)
	@echo 'Arm Compiler - building file: "$<"'
	"C:/ti/ti_cgt_arm_llvm_3.2.2.LTS/bin/tiarmclang.exe" -c @"C:/Users/hbhag/workspace_ccstheia/collector_1354/application/defines/collector.opt" @"ccsIncludes.opt"  -mcpu=cortex-m33 -mfloat-abi=hard -mfpu=fpv5-sp-d16 -mlittle-endian -Oz -DxTIMAC_ROM_IMAGE_BUILD -DBoard_EXCLUDE_NVS_EXTERNAL_FLASH -DFREERTOS_SUPPORT -DFREERTOS -gdwarf-3 -fdiagnostics-show-option -fshort-enums -munaligned-access -funsigned-char -fcommon -ffunction-sections -fno-strict-aliasing -MMD -MP -MF"syscfg/$(basename $(<F)).d_raw" -MT"$(@)" -I"C:/Users/hbhag/workspace_ccstheia/collector_1354/Release/syscfg" -std=gnu9x $(GEN_OPTS__FLAG) -o"$@" "$<"
	@echo 'Finished building: "$<"'
	@echo ' '


