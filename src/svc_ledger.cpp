#include "svc_ledger.h"
#include <M5Unified.h>
#include <SD.h>
#include <SPI.h>
#include <mbedtls/md.h>
#include <string.h>
#include "svc_settings.h"
#include "svc_time.h"
#include "watch_state.h"

// CoreS3 shares one SPI bus between the LCD and the SD slot.
static const int SD_SCK = 36;
static const int SD_MISO = 35;
static const int SD_MOSI = 37;
static const int SD_CS = 4;
static const char *LEDGER_PATH = "/watch_ledger.log";

static bool sha256(const uint8_t *a, size_t alen, const uint8_t *b, size_t blen,
                   uint8_t out[32]) {
    const mbedtls_md_info_t *info =
        mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!info) return false;
    mbedtls_md_context_t ctx;
    mbedtls_md_init(&ctx);
    bool ok = false;
    if (mbedtls_md_setup(&ctx, info, 0) == 0 &&
        mbedtls_md_starts(&ctx) == 0 &&
        mbedtls_md_update(&ctx, a, alen) == 0 &&
        mbedtls_md_update(&ctx, b, blen) == 0 &&
        mbedtls_md_finish(&ctx, out) == 0) {
        ok = true;
    }
    mbedtls_md_free(&ctx);
    return ok;
}

bool ledgerMountSD() {
    SPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
    g_ledger.sdOk = SD.begin(SD_CS, SPI, 20000000);
    return g_ledger.sdOk;
}

void ledgerBegin() {
    ledgerMountSD();
    ledgerAppend("BOOT", "watch firmware start");
}

void ledgerHeadHex(char *buf, size_t n, int bytes) {
    if (bytes > 32) bytes = 32;
    size_t pos = 0;
    for (int i = 0; i < bytes && pos + 3 < n; i++) {
        pos += snprintf(buf + pos, n - pos, "%02x", g_ledger.head[i]);
    }
    if (n) buf[pos < n ? pos : n - 1] = '\0';
}

void ledgerAppend(const char *event, const char *detail) {
    uint32_t epoch = timeEpochNow();
    char line[160];
    snprintf(line, sizeof(line), "%lu|%lu|%s|%s|bat=%d",
             (unsigned long)(g_ledger.seq + 1), (unsigned long)epoch, event,
             detail ? detail : "", g_pwr.batPct);

    uint8_t next[32];
    if (!sha256(g_ledger.head, 32, (const uint8_t *)line, strlen(line), next)) {
        return;
    }
    memcpy(g_ledger.head, next, 32);
    g_ledger.seq++;
    g_ledger.lastEventEpoch = epoch;
    snprintf(g_ledger.lastEvent, sizeof(g_ledger.lastEvent), "%s", event);
    g_ledger.written++;

    if (g_ledger.sdOk) {
        File f = SD.open(LEDGER_PATH, FILE_APPEND);
        if (f) {
            char hex[9];
            for (int i = 0; i < 4; i++) snprintf(hex + i * 2, 3, "%02x", next[i]);
            f.printf("%s|%s\n", line, hex);
            f.close();
        } else {
            g_ledger.sdOk = false;
        }
    }
    settingsSaveSoon();
}
