#include "sensor_bytes.h"

/*
 * Function: sensor_i2c_transfer
 * General role:
 *   Builds one TI I2C transaction object and sends it to the driver.
 *   The same helper is used for write-only, read-only, and write-then-read
 *   operations so the sensor drivers can share one simple path.
 *
 * Parameters:
 *   i2c - Open I2C handle that owns the bus.
 *   target_address - 7-bit I2C address of the device to talk to.
 *   tx - Optional buffer of bytes to write first. Use NULL for no write.
 *   tx_size - Number of bytes to send from tx.
 *   rx - Optional buffer that receives bytes from the device. Use NULL for no read.
 *   rx_size - Number of bytes to read into rx.
 *
 * Returns:
 *   true if the TI driver reports the transaction completed successfully.
 *   false if the TI driver reports the transaction failed.
 *
 */
bool sensor_i2c_transfer(I2C_Handle i2c,
                         uint_least8_t target_address,
                         const uint8_t *tx,
                         size_t tx_size,
                         uint8_t *rx,
                         size_t rx_size)
{
    I2C_Transaction transaction = {0};

    transaction.targetAddress = target_address;
    /* TI's driver expects a non-const write buffer pointer. */
    transaction.writeBuf = (void *)tx;
    transaction.writeCount = tx_size;
    transaction.readBuf = rx;
    transaction.readCount = rx_size;

    /* The TI driver handles start/stop timing once the transaction is filled in. */
    return I2C_transfer(i2c, &transaction);
}

/*
 * Function: sensor_u16_to_be16
 * General role:
 *   Splits one 16-bit host value into two bytes in big-endian order.
 *
 * Parameters:
 *   value - 16-bit value to split.
 *   bytes - Output buffer that receives the high byte first and low byte second.
 *
 * Returns:
 *   None.
 *
 */
void sensor_u16_to_be16(uint16_t value, uint8_t *bytes)
{
    /* Store the high byte first so the result is big-endian. */
    bytes[0] = (uint8_t)(value >> 8U);
    bytes[1] = (uint8_t)value;
}

/*
 * Function: sensor_be16_to_u16
 * General role:
 *   Combines two big-endian bytes into one host-side uint16_t value.
 *
 * Parameters:
 *   bytes - Pointer to a 2-byte buffer where bytes[0] is the high byte.
 *
 * Returns:
 *   Combined 16-bit unsigned integer.
 *
 */
uint16_t sensor_be16_to_u16(const uint8_t *bytes)
{
    /* Big-endian means the high byte comes first in the buffer. */
    return (uint16_t)(((uint16_t)bytes[0] << 8U) | bytes[1]);
}

/*
 * Function: sensor_le16_to_u16
 * General role:
 *   Combines two little-endian bytes into one host-side uint16_t value.
 *
 * Parameters:
 *   bytes - Pointer to a 2-byte buffer where bytes[0] is the low byte.
 *
 * Returns:
 *   Combined 16-bit unsigned integer.
 *
 */
uint16_t sensor_le16_to_u16(const uint8_t *bytes)
{
    /* Little-endian means the low byte comes first in the buffer. */
    return (uint16_t)((uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8U));
}

/*
 * Function: sensor_be24_to_u32
 * General role:
 *   Combines three big-endian bytes into one 24-bit value stored inside a
 *   32-bit integer.
 *
 * Parameters:
 *   bytes - Pointer to a 3-byte buffer where bytes[0] is the most significant byte.
 *
 * Returns:
 *   Combined 24-bit unsigned integer stored in a uint32_t.
 *
 */
uint32_t sensor_be24_to_u32(const uint8_t *bytes)
{
    /* The first byte is the most significant byte of the 24-bit value. */
    return ((uint32_t)bytes[0] << 16U) |
           ((uint32_t)bytes[1] << 8U) |
           (uint32_t)bytes[2];
}

/*
 * Function: sensor_be20_to_u32
 * General role:
 *   Combines three bytes that store a packed 20-bit big-endian value into
 *   one host-side uint32_t.
 *
 * Parameters:
 *   bytes - Pointer to a 3-byte buffer where bytes[0] is the most significant byte.
 *
 * Returns:
 *   Combined 20-bit unsigned integer stored in a uint32_t.
 *
 */
uint32_t sensor_be20_to_u32(const uint8_t *bytes)
{
    /*
     * The sensor stores the 20-bit value as:
     *   byte0 = bits[19:12]
     *   byte1 = bits[11:4]
     *   byte2[7:4] = bits[3:0]
     */
    return ((uint32_t)bytes[0] << 12U) |
           ((uint32_t)bytes[1] << 4U) |
           ((uint32_t)bytes[2] >> 4U);
}

