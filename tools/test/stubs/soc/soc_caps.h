// Declaration stub of ESP-IDF's soc/soc_caps.h for tools/test/build_matrix.py: the capabilities the SDK's headers
// test, per CONFIG_IDF_TARGET_*, copied from arduino-esp32 3.3's esp32, esp32c3 and esp32s3 soc_caps.h. That
// package has no ESP32-C61 or ESP32-S31 folder, so those targets define none: the headers take their fallback.
#pragma once

#if defined(CONFIG_IDF_TARGET_ESP32C3)
#define SOC_USB_SERIAL_JTAG_SUPPORTED 1
#define SOC_I2C_NUM (1U)
#elif defined(CONFIG_IDF_TARGET_ESP32S3)
#define SOC_USB_SERIAL_JTAG_SUPPORTED 1
#define SOC_I2C_NUM (2U)
#elif defined(CONFIG_IDF_TARGET_ESP32)
#define SOC_I2C_NUM (2U)
#endif
