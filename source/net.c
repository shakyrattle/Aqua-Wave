#include "net.h"

#include <3ds.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

#ifdef HAVE_CURL
#include <curl/curl.h>
#include "cacert_pem.h" /* Mozilla's certificate authorities (third_party/cacert.pem), built in with bin2s */
#include "lrclib.h"
#endif

#define SOC_BUFFER_SIZE 0x100000
#define MAX_BODY        (4u << 20)

static int  s_users;
static u32 *s_soc_buffer;
#ifdef HAVE_CURL
static bool s_have_ssl;
#endif

bool net_acquire(void)
{
    if (s_users > 0) {
        s_users++;
        return true;
    }
    s_soc_buffer = memalign(0x1000, SOC_BUFFER_SIZE);
    if (!s_soc_buffer)
        return false;
    if (R_FAILED(socInit(s_soc_buffer, SOC_BUFFER_SIZE))) {
        free(s_soc_buffer);
        s_soc_buffer = NULL;
        return false;
    }
#ifdef HAVE_CURL
    s_have_ssl = R_SUCCEEDED(sslcInit(0)); /* where mbedTLS gets its random numbers (it does not open it itself) */
    curl_global_init(CURL_GLOBAL_DEFAULT);
#endif
    s_users = 1;
    return true;
}

void net_release(void)
{
    if (s_users == 0 || --s_users > 0)
        return;
#ifdef HAVE_CURL
    curl_global_cleanup();
    if (s_have_ssl)
        sslcExit();
#endif
    socExit();
    free(s_soc_buffer);
    s_soc_buffer = NULL;
}

bool net_wifi_connected(void)
{
    u32 status = 0;
    if (R_FAILED(acInit()))
        return true; /* can't tell: try anyway */
    bool ok = R_SUCCEEDED(ACU_GetWifiStatus(&status)) && status != 0;
    acExit();
    return ok;
}

bool net_https_available(void)
{
#ifdef HAVE_CURL
    return true;
#else
    return false;
#endif
}

#ifdef HAVE_CURL
typedef struct {
    char  *data;
    size_t len, cap;
    bool   too_big;
} Body;

static size_t collect(char *ptr, size_t size, size_t count, void *user)
{
    Body *b = user;
    size_t n = size * count;
    if (b->len + n + 1 > MAX_BODY) {
        b->too_big = true;
        return 0;
    }
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 16384;
        while (cap < b->len + n + 1)
            cap *= 2;
        char *grown = realloc(b->data, cap);
        if (!grown)
            return 0;
        b->data = grown;
        b->cap = cap;
    }
    memcpy(b->data + b->len, ptr, n);
    b->len += n;
    b->data[b->len] = '\0';
    return n;
}

/* What every request needs. */
static void common_options(CURL *curl, const char *url)
{
    struct curl_blob ca = { (void *)cacert_pem, cacert_pem_size, CURL_BLOB_NOCOPY }; /* (curl copies this, not the data) */
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, LRCLIB_USER_AGENT);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &ca);
}

typedef struct {
    bool (*write)(const void *data, size_t size, void *context);
    void *context;
    const volatile bool *stop;
} Download;

static size_t pass_on(char *ptr, size_t size, size_t count, void *user)
{
    Download *d = user;
    return d->write(ptr, size * count, d->context) ? size * count : 0;
}

/* Called about once a second even while nothing arrives. */
static int watch_stop(void *user, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d)
{
    (void)a; (void)b; (void)c; (void)d;
    return *((Download *)user)->stop ? 1 : 0;
}
#endif

bool net_download(const char *url, bool (*write)(const void *data, size_t size, void *context), void *context,
                  long *status, const volatile bool *stop)
{
    *status = 0;
#ifdef HAVE_CURL
    CURL *curl = curl_easy_init();
    if (!curl)
        return false;
    Download d = { write, context, stop };
    common_options(curl, url);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L); /* an error page is not the file */
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 20L);
    curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 65536L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, pass_on);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &d);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, watch_stop);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &d);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    CURLcode result = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, status);
    curl_easy_cleanup(curl);
    return result == CURLE_OK;
#else
    (void)url; (void)write; (void)context; (void)stop;
    return false;
#endif
}

bool net_fetch(const char *url, char **body, size_t *len, long *status, void *context)
{
    (void)context;
    *body = NULL;
    *len = 0;
    *status = 0;
#ifdef HAVE_CURL
    CURL *curl = curl_easy_init();
    if (!curl)
        return false;
    Body b = { 0 };
    common_options(curl, url);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &b);
    CURLcode result = curl_easy_perform(curl);
    if (result == CURLE_OK)
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, status);
    curl_easy_cleanup(curl);
    if (result != CURLE_OK) {
        free(b.data);
        return false;
    }
    *body = b.data;
    *len = b.len;
    return true;
#else
    (void)url;
    return false;
#endif
}
