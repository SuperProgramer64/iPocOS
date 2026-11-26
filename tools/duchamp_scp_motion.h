#ifndef DUCHAMP_SCP_MOTION_H
#define DUCHAMP_SCP_MOTION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/*
 * MT6897 sensorhub share_mem_data ABI, packed and little-endian.
 * Report native counts. Scaling needs this sensor's gain from share_mem_info,
 * and timestamps need the host/SCP clock synchronization.
 */
#define SCP_MOTION_RECORD_BYTES 36

struct scp_gyro_sample {
	int64_t timestamp_ns;
	int32_t axis[3];
	uint8_t accuracy;
};

static inline bool
scp_gyro_decode(const uint8_t *record, size_t length, struct scp_gyro_sample *sample)
{
	if (length != SCP_MOTION_RECORD_BYTES || record[0] != 4 || record[1] != 0) {
		return false;
	}
	struct scp_gyro_sample result = { .accuracy = record[2] };
	memcpy(&result.timestamp_ns, record + 4, sizeof(result.timestamp_ns));
	if (result.timestamp_ns <= 0) {
		return false;
	}
	memcpy(result.axis, record + 12, sizeof(result.axis));
	*sample = result;
	return true;
}

#endif
