#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

// ==== Version-agnostic callback argument macros ====
#if defined(ESP_IDF_VERSION_MAJOR) && (ESP_IDF_VERSION_MAJOR >= 5)
// Arduino core 3.x / ESP-IDF 5.x
  #define SEND_CB_ARGS  const wifi_tx_info_t* /*tx_info*/, esp_now_send_status_t status
  #define RECV_CB_ARGS  const esp_now_recv_info_t* /*info*/, const uint8_t* data, int len
#else
// Arduino core 2.x / ESP-IDF 4.x
  #define SEND_CB_ARGS  const uint8_t* /*mac*/, esp_now_send_status_t status
  #define RECV_CB_ARGS  const uint8_t* /*mac*/, const uint8_t* data, int len
#endif

// ====== LED (active-low friendly for ESP32-C3) ======
#ifndef LED_PIN
#define LED_PIN 8                 // built-in LED on many ESP32-C3 boards
#endif
#ifndef LED_ACTIVE_LOW
#define LED_ACTIVE_LOW 1          // C3 onboard LEDs are usually active-low (LOW=ON)
#endif

static inline void ledInit() {
  pinMode(LED_PIN, OUTPUT);
  // ensure LED is OFF at boot
  digitalWrite(LED_PIN, LED_ACTIVE_LOW ? HIGH : LOW);
}
static inline void ledWrite(bool on) {
  digitalWrite(LED_PIN, LED_ACTIVE_LOW ? (on ? LOW : HIGH) : (on ? HIGH : LOW));
}
static inline void blink(uint16_t ms = 50) {
  ledWrite(true);
  delay(ms);
  ledWrite(false);
}

// ====== ESP-NOW broadcast helper ======
uint8_t kBroadcastAddr[] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
static bool addBroadcastPeer() {
  esp_now_peer_info_t peer{};
  memcpy(peer.peer_addr, kBroadcastAddr, 6);
  peer.channel = 0;
  peer.encrypt = false;
  if (esp_now_is_peer_exist(kBroadcastAddr)) return true;
  return esp_now_add_peer(&peer) == ESP_OK;
}

// ====== Package definition (fits in 1 ESP-NOW frame) ======
#define MAX_DATA_LEN 232  // 250 - 16(UUID) - 2(length)

typedef struct __attribute__((packed)) {
  uint32_t uuid[4];          // 128-bit UUID (random)
  uint16_t length;           // bytes used in data[]
  char     data[MAX_DATA_LEN];
} struct_package;

// ====== UUID helpers ======
static inline void uuid_random(uint32_t out[4]) {
  // Call after WiFi.mode(WIFI_STA) so RNG is fully available
  out[0] = esp_random();
  out[1] = esp_random();
  out[2] = esp_random();
  out[3] = esp_random();
}
static inline bool uuid_equal(const uint32_t a[4], const uint32_t b[4]) {
  return (a[0]==b[0]) && (a[1]==b[1]) && (a[2]==b[2]) && (a[3]==b[3]);
}

// ====== Duplicate suppression: FIFO of 64 UUIDs ======
#define UUID_CACHE_CAP 64
struct UuidCache {
  uint32_t ids[UUID_CACHE_CAP][4];
  uint16_t count = 0;
  uint16_t head  = 0; // next insert index
} cache;

static inline bool cache_contains(const uint32_t uuid[4]) {
  // Reverse scan (newest first); tiny and fine for 64 entries
  for (uint16_t i = 0; i < cache.count; ++i) {
    uint16_t idx = (cache.head + UUID_CACHE_CAP - 1 - i) % UUID_CACHE_CAP;
    if (uuid_equal(cache.ids[idx], uuid)) return true;
  }
  return false;
}
static inline void cache_insert(const uint32_t uuid[4]) {
  memcpy(cache.ids[cache.head], uuid, sizeof(uint32_t) * 4);
  cache.head = (cache.head + 1) % UUID_CACHE_CAP;
  if (cache.count < UUID_CACHE_CAP) cache.count++;
}

// === SENDER ONLY BLOCK ===

struct_package outPkg;
constexpr uint16_t SEND_INTERVAL_MS = 1000;

void onSent(SEND_CB_ARGS) {
  Serial.println(status == ESP_NOW_SEND_SUCCESS ? "Sender: OK" : "Sender: FAIL");
}

void setup() {
  Serial.begin(115200);
  ledInit();

  WiFi.mode(WIFI_STA);
  // Optional LR mode (enable on ALL nodes if used)
  esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_LR);

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed!");
    while (true) delay(1000);
  }
  esp_now_register_send_cb(onSent);
  addBroadcastPeer();

  // Constant payload for the example
  const char* msg = "reboot";
  outPkg.length = strlen(msg);                  // 6
  memcpy(outPkg.data, msg, outPkg.length);      // no '\0' required
}

void loop() {
  // New UUID for every message
  uuid_random(outPkg.uuid);

  // Send
  esp_err_t err = esp_now_send(kBroadcastAddr,
                               reinterpret_cast<const uint8_t*>(&outPkg),
                               sizeof(outPkg));
  if (err != ESP_OK) {
    Serial.printf("Sender: send error %d\n", err);
  }
  blink(30);
  delay(SEND_INTERVAL_MS);
}

