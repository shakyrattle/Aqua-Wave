#ifndef NET_H
#define NET_H

/*
 * Networking on the 3DS: the socket service (shared by the computer transfer
 * and online lyrics) and HTTPS downloads (online lyrics).
 *
 * HTTPS uses devkitPro's curl with mbedTLS, because the 3DS's own HTTPS
 * service can't speak to modern servers (LRCLIB only accepts TLS 1.2+ with
 * elliptic-curve keys). The Makefile builds it in when curl is installed
 * (sudo dkp-pacman -S 3ds-curl); otherwise net_https_available() is false.
 */

#include <stdbool.h>
#include <stddef.h>

/* Starts the socket service (counted: each acquire needs a release). */
bool net_acquire(void);
void net_release(void);

/* True when the 3DS is connected to a Wi-Fi network. */
bool net_wifi_connected(void);

/* True when this build can make HTTPS requests. */
bool net_https_available(void);

/*
 * GET `url` (HTTPS, certificates checked). *body (malloc'd, NUL-terminated)
 * and *status receive the answer. False when the request couldn't be made.
 * Matches LrclibFetch, so it can be handed to lrclib_download (context unused).
 */
bool net_fetch(const char *url, char **body, size_t *len, long *status, void *context);

/*
 * GET `url` straight to `write`, piece by piece (false from it stops the
 * download), without holding it in memory: for files of any size. Only HTTPS,
 * also where the server sends it on to. False when it didn't all arrive;
 * *status is the server's answer (404: no such file), 0 without one. Stops
 * when *stop becomes true.
 */
bool net_download(const char *url, bool (*write)(const void *data, size_t size, void *context), void *context,
                  long *status, const volatile bool *stop);

#endif
