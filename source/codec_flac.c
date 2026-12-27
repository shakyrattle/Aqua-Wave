/*
 * Implementation of dr_flac (third_party/dr_flac.h, public domain or MIT-0).
 * Built with warnings off because it is third-party code; see decoder.c for its use.
 * CRC checks are skipped to save CPU time on the 3DS; Ogg-wrapped FLAC is not used.
 */
#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_CRC
#define DR_FLAC_NO_OGG
#include "third_party/dr_flac.h"
