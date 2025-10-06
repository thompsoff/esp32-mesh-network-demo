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

// ====== PACKET ======
#define MAX_DATA_LEN 128

typedef struct __attribute__((packed)) {
  uint8_t  id;                // originator id (emitter id)
  uint32_t counter;           // ping number from the emitter
  uint16_t length;            // payload length
  char     data[MAX_DATA_LEN];// payload (empty for test)
} struct_message;

// ====== LED (active-low friendly for ESP32-C3) ======
#ifndef LED_PIN
#define LED_PIN 8                 // built-in LED on many ESP32-C3 boards
#endif
#ifndef LED_ACTIVE_LOW
#define LED_ACTIVE_LOW 1          // C3 onboard LEDs are usually active-low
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

// ====== Broadcast peer helper ======
uint8_t kBroadcastAddr[] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};

bool addBroadcastPeer() {
  esp_now_peer_info_t peer{};
  memcpy(peer.peer_addr, kBroadcastAddr, 6);
  peer.channel = 0;     // stay on current channel
  peer.encrypt = false;
  if (esp_now_is_peer_exist(kBroadcastAddr)) return true;
  return esp_now_add_peer(&peer) == ESP_OK;
}

// ====== Duplicate suppression (ring buffer) ======
struct SeenKey { uint8_t id; uint32_t counter; };
#define SEEN_CAPACITY 64

SeenKey seen[SEEN_CAPACITY];
uint16_t seenCount = 0;
uint16_t seenHead  = 0;

bool seen_contains(uint8_t id, uint32_t counter) {
  for (uint16_t i = 0; i < seenCount; ++i) {
    uint16_t idx = (seenHead + SEEN_CAPACITY - 1 - i + SEEN_CAPACITY) % SEEN_CAPACITY;
    if (seen[idx].id == id && seen[idx].counter == counter) return true;
  }
  return false;
}

void seen_insert(uint8_t id, uint32_t counter) {
  seen[seenHead] = {id, counter};
  seenHead = (seenHead + 1) % SEEN_CAPACITY;
  if (seenCount < SEEN_CAPACITY) seenCount++;
}
// === Paste the COMMON BLOCK above this line ===

struct_message outMsg;
uint32_t counter = 0;
const uint8_t ORIGIN_ID = 1;

void onSent(SEND_CB_ARGS) {
  Serial.printf("Emitter: sent #%lu -> %s\n",
                outMsg.counter,
                status == ESP_NOW_SEND_SUCCESS ? "OK" : "Fail");
}

void setup() {
  Serial.begin(115200);
  ledInit();

  WiFi.mode(WIFI_STA);
  // Optional long-range (enable on ALL nodes if used)
  esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_LR);

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed!");
    while (true) delay(1000);
  }

  esp_now_register_send_cb(onSent);
  addBroadcastPeer();

  const char payload[] = "reboot";     // 6 characters, no terminator counted
  outMsg.id = ORIGIN_ID;
  outMsg.length = (uint16_t)(sizeof(payload) - 1);
  memcpy(outMsg.data, payload, outMsg.length);

  randomSeed((uint32_t)esp_timer_get_time());
}


void make_reboot_msg(void) {
    // Zero everything (handy for padding / unused bytes)
    memset(&outMsg, 0, sizeof(outMsg));

    outMsg.id      = 1;
    outMsg.counter = counter++;

    const char payload[] = "reboot";     // 6 characters, no terminator counted
    outMsg.length = (uint16_t)(sizeof(payload) - 1);
    
    // Copy payload (truncate if MAX_DATA_LEN < 6)
    size_t to_copy = outMsg.length;
    if (to_copy > MAX_DATA_LEN) {
        to_copy   = MAX_DATA_LEN;
        outMsg.length = (uint16_t)MAX_DATA_LEN;
    }
    memcpy(outMsg.data, payload, to_copy);

    // Optional: null-terminate if there's room (doesn't affect length)
    if (to_copy < MAX_DATA_LEN) {
        outMsg.data[to_copy] = '\0';
    }
}

void loop() {
  outMsg.counter = counter++;

  esp_err_t err = esp_now_send(kBroadcastAddr,
                               reinterpret_cast<const uint8_t*>(&outMsg),
                               sizeof(outMsg));
  if (err != ESP_OK) {
    Serial.printf("Emitter: send error %d\n", err);
  }
  blink(30); // blink on send
  delay(1000);
}
