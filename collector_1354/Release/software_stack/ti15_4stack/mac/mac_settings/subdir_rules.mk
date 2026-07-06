################################################################################
# Automatically-generated file. Do not edit!
################################################################################

SHELL = cmd.exe

# Each subdirectory must supply rules for building sources it contributes
software_stack/ti15_4stack/mac/mac_settings/mac_cfg.o: C:/ti/simplelink_cc13xx_cc26xx_sdk_8_33_00_16/source/ti/ti154stack/high_level/mac_cfg.c $(GEN_OPTS) | $(GEN_FILES) $(GEN_MISC_FILES)
	@echo 'Arm Compiler - building file: "$<"'
	"C:/ti/ti_cgt_arm_llvm_3.2.2.LTS/bin/tiarmclang.exe" -c @"C:/Users/hbhag/workspace_ccstheia/collector_1354/application/defines/collector.opt" @"ccsIncludes.opt"  -mcpu=cortex-m33 -mfloat-abi=hard -mfpu=fpv5-sp-d16 -mlittle-endian -Oz -DxTIMAC_ROM_IMAGE_BUILD -DBoard_EXCLUDE_NVS_EXTERNAL_FLASH -DFREERTOS_SUPPORT -DFREERTOS -gdwarf-3 -fdiagnostics-show-option -fshort-enums -munaligned-access -funsigned-char -fcommon -ffunction-sections -fno-strict-aliasing -MMD -MP -MF"software_stack/ti15_4stack/mac/mac_settings/$(basename $(<F)).d_raw" -MT"$(@)" -I"C:/Users/hbhag/workspace_ccstheia/collector_1354/Release/syscfg" -std=gnu9x $(GEN_OPTS__FLAG) -o"$@" "$<"
	@echo 'Finished building: "$<"'
	@echo ' '

software_stack/ti15_4stack/mac/mac_settings/mac_settings.o: C:/ti/simplelink_cc13xx_cc26xx_sdk_8_33_00_16/source/ti/ti154stack/low_level/cc13xx/mac_settings.c $(GEN_OPTS) | $(GEN_FILES) $(GEN_MISC_FILES)
	@echo 'Arm Compiler - building file: "$<"'
	"C:/ti/ti_cgt_arm_llvm_3.2.2.LTS/bin/tiarmclang.exe" -c @"C:/Users/hbhag/workspace_ccstheia/collector_1354/application/defines/collector.opt" @"ccsIncludes.opt"  -mcpu=cortex-m33 -mfloat-abi=hard -mfpu=fpv5-sp-d16 -mlittle-endian -Oz -DxTIMAC_ROM_IMAGE_BUILD -DBoard_EXCLUDE_NVS_EXTERNAL_FLASH -DFREERTOS_SUPPORT -DFREERTOS -gdwarf-3 -fdiagnostics-show-option -fshort-enums -munaligned-access -funsigned-char -fcommon -ffunction-sections -fno-strict-aliasing -MMD -MP -MF"software_stack/ti15_4stack/mac/mac_settings/$(basename $(<F)).d_raw" -MT"$(@)" -I"C:/Users/hbhag/workspace_ccstheia/collector_1354/Release/syscfg" -std=gnu9x $(GEN_OPTS__FLAG) -o"$@" "$<"
	@echo 'Finished building: "$<"'
	@echo ' '

software_stack/ti15_4stack/mac/mac_settings/mac_user_config.o: C:/ti/simplelink_cc13xx_cc26xx_sdk_8_33_00_16/source/ti/ti154stack/common/boards/mac_user_config.c $(GEN_OPTS) | $(GEN_FILES) $(GEN_MISC_FILES)
	@echo 'Arm Compiler - building file: "$<"'
	"C:/ti/ti_cgt_arm_llvm_3.2.2.LTS/bin/tiarmclang.exe" -c @"C:/Users/hbhag/workspace_ccstheia/collector_1354/application/defines/collector.opt" @"ccsIncludes.opt"  -mcpu=cortex-m33 -mfloat-abi=hard -mfpu=fpv5-sp-d16 -mlittle-endian -Oz -DxTIMAC_ROM_IMAGE_BUILD -DBoard_EXCLUDE_NVS_EXTERNAL_FLASH -DFREERTOS_SUPPORT -DFREERTOS -gdwarf-3 -fdiagnostics-show-option -fshort-enums -munaligned-access -funsigned-char -fcommon -ffunction-sections -fno-strict-aliasing -MMD -MP -MF"software_stack/ti15_4stack/mac/mac_settings/$(basename $(<F)).d_raw" -MT"$(@)" -I"C:/Users/hbhag/workspace_ccstheia/collector_1354/Release/syscfg" -std=gnu9x $(GEN_OPTS__FLAG) -o"$@" "$<"
	@echo 'Finished building: "$<"'
	@echo ' '


