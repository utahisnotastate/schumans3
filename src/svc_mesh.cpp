#include "svc_mesh.h"
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <string.h>
#include "watch_state.h"

static const uint8_t kBroadcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static uint32_t g_lastBeaconMs = 0;

enum MeshMsgType : uint8_t { MSG_BEACON = 1, MSG_INTENT = 2 };

struct __attribute__((packed)) MeshMsg {
    uint8_t ver;
    uint8_t type;
    char name[10];
    int8_t batPct;
    uint8_t flags;
    char payload[24];
};

static MeshPeer *findPeer(const uint8_t *mac) {
    for (int i = 0; i < MESH_MAX_PEERS; i++) {
        if (g_mesh.peers[i].used &&
            memcmp(g_mesh.peers[i].mac, mac, 6) == 0) {
            return &g_mesh.peers[i];
        }
    }
    return nullptr;
}

static MeshPeer *claimPeer(const uint8_t *mac) {
    MeshPeer *p = findPeer(mac);
    if (p) return p;
    for (int i = 0; i < MESH_MAX_PEERS; i++) {
        if (!g_mesh.peers[i].used) {
            g_mesh.peers[i].used = true;
            memcpy(g_mesh.peers[i].mac, mac, 6);
            return &g_mesh.peers[i];
        }
    }
    // Table full — evict the stalest entry.
    int oldest = 0;
    for (int i = 1; i < MESH_MAX_PEERS; i++) {
        if (g_mesh.peers[i].lastSeenMs < g_mesh.peers[oldest].lastSeenMs) {
            oldest = i;
        }
    }
    memset(&g_mesh.peers[oldest], 0, sizeof(MeshPeer));
    g_mesh.peers[oldest].used = true;
    memcpy(g_mesh.peers[oldest].mac, mac, 6);
    return &g_mesh.peers[oldest];
}

static void handleMsg(const uint8_t *mac, const uint8_t *data, int len) {
    if (len < (int)sizeof(MeshMsg)) return;
    MeshMsg m;
    memcpy(&m, data, sizeof(MeshMsg));
    if (m.ver != MESH_PROTO_VER) return;

    MeshPeer *p = claimPeer(mac);
    m.name[sizeof(m.name) - 1] = '\0';
    snprintf(p->name, sizeof(p->name), "%s", m.name);
    p->batPct = m.batPct;
    p->lastSeenMs = millis();
    g_mesh.recv++;

    if (m.type == MSG_INTENT) {
        m.payload[sizeof(m.payload) - 1] = '\0';
        snprintf(g_mesh.lastIntent, sizeof(g_mesh.lastIntent), "%s", m.payload);
    }
}

#if ESP_ARDUINO_VERSION_MAJOR >= 3
static void onRecv(const esp_now_recv_info_t *info, const uint8_t *data,
                   int len) {
    handleMsg(info->src_addr, data, len);
    MeshPeer *p = findPeer(info->src_addr);
    if (p && info->rx_ctrl) p->rssi = info->rx_ctrl->rssi;
}
#else
static void onRecv(const uint8_t *mac, const uint8_t *data, int len) {
    handleMsg(mac, data, len);
}
#endif

void meshSetName(const char *name) {
    snprintf(g_mesh.selfName, sizeof(g_mesh.selfName), "%s", name);
}

bool meshBegin() {
    if (g_mesh.ready) return true;
    WiFi.mode(WIFI_STA);
    WiFi.disconnect(false, false);
    delay(50);

    if (esp_now_init() != ESP_OK) {
        g_mesh.ready = false;
        return false;
    }
    esp_now_register_recv_cb(onRecv);

    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, kBroadcast, 6);
    peer.channel = 0;          // use whatever channel the interface is on
    peer.encrypt = false;
    peer.ifidx = WIFI_IF_STA;
    esp_now_add_peer(&peer);

    uint8_t mac[6];
    esp_wifi_get_mac(WIFI_IF_STA, mac);
    memcpy(g_mesh.selfMac, mac, 6);
    if (g_mesh.selfName[0] == '\0') {
        snprintf(g_mesh.selfName, sizeof(g_mesh.selfName), "S3-%02X%02X",
                 mac[4], mac[5]);
    }
    uint8_t ch;
    wifi_second_chan_t sec;
    esp_wifi_get_channel(&ch, &sec);
    g_mesh.channel = ch;

    g_mesh.ready = true;
    g_mesh.enabled = true;
    g_ui.wifiOn = true;
    return true;
}

void meshEnd() {
    if (!g_mesh.ready) return;
    esp_now_unregister_recv_cb();
    esp_now_deinit();
    WiFi.mode(WIFI_OFF);
    g_mesh.ready = false;
    g_mesh.enabled = false;
    g_ui.wifiOn = false;
    for (int i = 0; i < MESH_MAX_PEERS; i++) g_mesh.peers[i].used = false;
}

static bool sendMsg(MeshMsgType type, const char *payload) {
    if (!g_mesh.ready) return false;
    MeshMsg m = {};
    m.ver = MESH_PROTO_VER;
    m.type = (uint8_t)type;
    snprintf(m.name, sizeof(m.name), "%s", g_mesh.selfName);
    m.batPct = (int8_t)g_pwr.batPct;
    m.flags = (g_running ? 0x01 : 0) | (g_env.present ? 0x02 : 0);
    if (payload) snprintf(m.payload, sizeof(m.payload), "%s", payload);
    esp_err_t r = esp_now_send(kBroadcast, (const uint8_t *)&m, sizeof(m));
    if (r == ESP_OK) {
        g_mesh.sent++;
        return true;
    }
    return false;
}

bool meshBroadcastIntent(const char *intent) {
    return sendMsg(MSG_INTENT, intent);
}

void meshTick(uint32_t nowMs) {
    if (!g_mesh.ready) return;
    if (nowMs - g_lastBeaconMs >= MESH_BEACON_MS) {
        g_lastBeaconMs = nowMs;
        sendMsg(MSG_BEACON, nullptr);
    }
    for (int i = 0; i < MESH_MAX_PEERS; i++) {
        if (g_mesh.peers[i].used &&
            (nowMs - g_mesh.peers[i].lastSeenMs) > MESH_PEER_TIMEOUT_MS) {
            g_mesh.peers[i].used = false;
        }
    }
}

int meshLivePeerCount(uint32_t nowMs) {
    int n = 0;
    for (int i = 0; i < MESH_MAX_PEERS; i++) {
        if (g_mesh.peers[i].used &&
            (nowMs - g_mesh.peers[i].lastSeenMs) <= MESH_PEER_TIMEOUT_MS) {
            n++;
        }
    }
    return n;
}
