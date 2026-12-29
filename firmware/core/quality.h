#ifndef OWL_QUALITY_H
#define OWL_QUALITY_H

#include <stdbool.h>
#include <stdint.h>

enum {
    OWL_INVALID = 1u << 0,
    OWL_STALE = 1u << 1,
    OWL_TIMEOUT = 1u << 2,
    OWL_CHECKSUM = 1u << 3,
    OWL_IO_ERROR = 1u << 4,
    OWL_SATURATED = 1u << 5,
    OWL_OCCLUDED = 1u << 6,
    OWL_BAD_UNIT = 1u << 7,
    OWL_OUT_OF_RANGE = 1u << 8,
    OWL_BAD_TIME = 1u << 9,
    OWL_OTHER_BOOT = 1u << 10,
    OWL_BAD_KIND = 1u << 11,
    OWL_BAD_POLICY = 1u << 12,
    OWL_SUSPECT = 1u << 13,
    OWL_NUMERIC_ERROR = 1u << 14
};

#define OWL_ERRORS (OWL_TIMEOUT | OWL_CHECKSUM | OWL_IO_ERROR | OWL_SATURATED | \
                    OWL_OCCLUDED | OWL_BAD_UNIT | OWL_OUT_OF_RANGE | OWL_BAD_TIME | \
                    OWL_OTHER_BOOT | OWL_BAD_KIND | OWL_BAD_POLICY | OWL_NUMERIC_ERROR)
#define OWL_KNOWN_FLAGS (OWL_INVALID | OWL_STALE | OWL_ERRORS | OWL_SUSPECT)

/* Preserve unknown bits for diagnostics, but never accept them as good data. */
static inline bool OwlQualityInvalid(uint32_t flags)
{
    return (flags & (OWL_INVALID | OWL_ERRORS)) != 0 ||
           (flags & ~(uint32_t)OWL_KNOWN_FLAGS) != 0;
}

/* Only the two summary bits exist in env v1. SUSPECT alone remains usable. */
static inline uint32_t OwlEnvV1Flags(uint32_t flags)
{
    return (OwlQualityInvalid(flags) ? 1u : 0u) | ((flags & OWL_STALE) ? 2u : 0u);
}
#endif
