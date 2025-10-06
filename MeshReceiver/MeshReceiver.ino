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

const char* triggerMessage = "reboot";
const uint16_t triggerLength = 6;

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
// === END COMMON BLOCK ===


// ====== Receiver-specific additions ======
#ifndef SIGNAL_PIN
#define SIGNAL_PIN A4
#endif

static inline void signalInit() {
  pinMode(SIGNAL_PIN, OUTPUT);
  digitalWrite(SIGNAL_PIN, LOW); // inactive by default
}

// Blink LED (active-low) and drive SIGNAL_PIN HIGH for the same ON duration
static inline void blinkWithSignal(uint16_t ms = 50) {
  digitalWrite(SIGNAL_PIN, HIGH);  // start external signal
  ledWrite(true);                  // LED ON (active-low aware)
  delay(ms);
  ledWrite(false);                 // LED OFF
  digitalWrite(SIGNAL_PIN, LOW);   // stop external signal
}

struct_message inMsg;

void onRecv(RECV_CB_ARGS) {
  if (len < (int)sizeof(struct_message)) {
    Serial.printf("Receiver: short packet (%d bytes)\n", len);
    return;
  }
  memcpy(&inMsg, data, sizeof(inMsg));

  // Drop duplicates
  if (seen_contains(inMsg.id, inMsg.counter)) return;
  seen_insert(inMsg.id, inMsg.counter);

  Serial.printf("Receiver: Ping #%lu from origin ID %u, len=%u\n",
                inMsg.counter, inMsg.id, inMsg.length);


  if (inMsg.length == triggerLength && strncmp(inMsg.data, triggerMessage, triggerLength) == 0) {
    Serial.println("Match found!");
    // Blink and assert SIGNAL_PIN simultaneously
    blinkWithSignal(50);
  } else {
    Serial.println("No match.");
    blink(2000);
  }

  // If later carrying data:
  if (inMsg.length > 0) Serial.printf("Data: %.*s\n", inMsg.length, inMsg.data);
}

void setup() {
  Serial.begin(115200);
  ledInit();
  signalInit();

  WiFi.mode(WIFI_STA);
  esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_LR);

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed!");
    while (true) delay(1000);
  }
  esp_now_register_recv_cb(onRecv);
}

void loop() {
  // idle
}
