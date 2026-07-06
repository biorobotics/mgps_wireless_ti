#ifndef SENSORS_SENSOR_BYTES_H
#define SENSORS_SENSOR_BYTES_H
#include <stddef.h>
#include <stdint.h>
#include <ti/drivers/I2C.h>
/*
 * Helpers for converting between sensor byte streams and host integers.
 * Keep this file limited to generic byte-order and I2C transfer utilities
 * that are reusable across multiple sensor drivers.
 */

#define EMPTY_WRITE 0U
#define EMPTY_READ  0U

/*
 * Function: sensor_i2c_transfer
 * General role:
 *   Performs one generic I2C transfer.
 *   It can do a pure write, a pure read, or a write-then-read depending on
 *   which buffers and lengths are provided.
 *
 * Parameters:
 *   i2c - Open I2C handle that owns the bus.
 *   target_address - 7-bit I2C address of the device to talk to.
 *   tx - Input buffer holding bytes to write first, or NULL for no write.
 *   tx_size - Number of bytes to send from tx.
 *   rx - Output buffer that receives returned bytes, or NULL for no read.
 *   rx_size - Number of bytes to read into rx.
 *
 * Returns:
 *   true if the I2C transfer succeeds.
 *   false if the transfer fails.
 */
bool sensor_i2c_transfer(I2C_Handle i2c,
                         uint_least8_t target_address,
                         const uint8_t *tx,
                         size_t tx_size,
                         uint8_t *rx,
                         size_t rx_size);

/*
 * These aliases keep the call sites readable while still routing every normal
 * I2C operation through the same underlying transfer helper.
 */
#define sensor_i2c_read sensor_i2c_transfer
#define sensor_i2c_write sensor_i2c_transfer
#define sensor_i2c_write_read sensor_i2c_transfer

/*
 * Function: sensor_u16_to_be16
 * General role:
 *   Splits one uint16_t value into two big-endian bytes.
 *
 * Parameters:
 *   value - 16-bit value to split.
 *   bytes - Output buffer that receives the 2 bytes.
 *
 * Returns:
 *   None.
 */
void sensor_u16_to_be16(uint16_t value, uint8_t *bytes);

/*
 * Function: sensor_be16_to_u16
 * General role:
 *   Converts two big-endian bytes into one uint16_t value.
 *
 * Parameters:
 *   bytes - Pointer to a 2-byte big-endian buffer.
 *
 * Returns:
 *   The combined 16-bit value.
 */
uint16_t sensor_be16_to_u16(const uint8_t *bytes);

/*
 * Function: sensor_le16_to_u16
 * General role:
 *   Converts two little-endian bytes into one uint16_t value.
 *
 * Parameters:
 *   bytes - Pointer to a 2-byte little-endian buffer.
 *
 * Returns:
 *   The combined 16-bit value.
 */
uint16_t sensor_le16_to_u16(const uint8_t *bytes);

/*
 * Function: sensor_be24_to_u32
 * General role:
 *   Converts three big-endian bytes into one uint32_t value.
 *
 * Parameters:
 *   bytes - Pointer to a 3-byte big-endian buffer.
 *
 * Returns:
 *   The combined 24-bit value stored inside a uint32_t.
 */
uint32_t sensor_be24_to_u32(const uint8_t *bytes);

/*
 * Function: sensor_be20_to_u32
 * General role:
 *   Converts a packed 20-bit big-endian value into one uint32_t value.
 *   This format uses 3 bytes where the lowest 4 bits of the third byte are
 *   padding and the upper 20 bits hold the real data.
 *
 * Parameters:
 *   bytes - Pointer to a 3-byte buffer containing the packed 20-bit value.
 *
 * Returns:
 *   The combined 20-bit value stored inside a uint32_t.
 */
uint32_t sensor_be20_to_u32(const uint8_t *bytes);

#endif
