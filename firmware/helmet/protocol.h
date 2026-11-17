// =============================================================================
//  Smart Safety Helmet — ESP-NOW protocol, helmet <-> wrist device
//  THIS FILE MUST BE IDENTICAL in the helmet firmware and the wrist app.
//  Plain C header (no C++ features) so the ESP-IDF wrist app can use it too.
// =============================================================================
#pragma once
#include <stdint.h>

#define SSH_PROTO_MAGIC    0x5348   /* "SH" */
#define SSH_PROTO_VERSION  1

typedef enum {
  /* wrist -> helmet */
  PKT_HEARTBEAT   = 0x01,
  PKT_VITALS      = 0x02,
  PKT_SOS         = 0x03,
  PKT_FALL_CANCEL = 0x04,
  PKT_WIFI_CONFIG = 0x05,   /* Wi-Fi + server address; watch -> helmet, or helmet -> watch as the
                               answer to PKT_WIFI_REQUEST */
  PKT_ALARM_ACK   = 0x08,   /* wearer pressed OK on an alarm card: silence/close that alarm on the helmet */
  PKT_SOS_CANCEL  = 0x07,   /* wearer cancels an SOS from the watch (hold 3 s); header only, repeated until ACK */
  PKT_WIFI_REQUEST = 0x06,  /* watch has no Wi-Fi: asks the helmet for its saved Wi-Fi (header only) */
  /* helmet -> wrist */
  PKT_ALERT       = 0x10,
  PKT_STATUS      = 0x11,
  PKT_ACK         = 0x12,
} PacketType;

typedef enum {
  ALARM_NONE                   = 0,
  ALARM_FALL_DETECTED          = 1,
  ALARM_IMPACT                 = 2,
  ALARM_SOS                    = 3,
  ALARM_GAS_WARNING            = 4,
  ALARM_GAS_DANGER             = 5,
  ALARM_HEAT_STRESS            = 6,
  ALARM_HR_ABNORMAL            = 7,
  ALARM_SPO2_LOW               = 8,
  ALARM_WRIST_DISCONNECTED     = 9,
  ALARM_BATTERY_LOW            = 10,  /* helmet battery */
  ALARM_BATTERY_CRITICAL       = 11,
  ALARM_WRIST_BATTERY_LOW      = 12,  /* wrist battery */
  ALARM_WRIST_BATTERY_CRITICAL = 13,
  ALARM_COUNT
} AlarmCode;

typedef enum { SEV_LOW = 0, SEV_MEDIUM = 1, SEV_HIGH = 2, SEV_CRITICAL = 3 } Severity;

typedef enum {
  ALARM_STATE_CLEARED = 0,
  ALARM_STATE_ACTIVE  = 1,
  ALARM_STATE_PENDING = 2,   /* used for falls: waiting for "I'm OK" from the worker */
} AlarmState;

typedef enum { GAS_WARMUP = 0, GAS_NORMAL = 1, GAS_LEVEL_WARNING = 2, GAS_LEVEL_DANGER = 3 } GasLevel;

/* Flag bits */
#define VITAL_FLAG_VALID    0x01   /* bpm/spo2 can be trusted */
#define VITAL_FLAG_STILL    0x02   /* hand was still during the measurement */
#define VITAL_FLAG_CONTACT  0x04   /* sensor touches the skin */

#define STATUS_FLAG_WIFI         0x01
#define STATUS_FLAG_MQTT         0x02
#define STATUS_FLAG_GAS_WARMUP   0x04
#define STATUS_FLAG_FALL_PENDING 0x08
#define STATUS_FLAG_SETUP        0x10   /* helmet has no working Wi-Fi and asks for a WIFI_CONFIG */

#pragma pack(push, 1)

typedef struct {
  uint16_t magic;     /* SSH_PROTO_MAGIC */
  uint8_t  version;   /* SSH_PROTO_VERSION */
  uint8_t  type;      /* PacketType */
  uint16_t seq;
} PktHeader;

typedef struct {
  PktHeader h;
  uint8_t battery;    /* % (255 = unknown) */
} HeartbeatPkt;

typedef struct {
  PktHeader h;
  uint8_t bpm;        /* 0 = none */
  uint8_t spo2;       /* % (0 = none) */
  uint8_t flags;      /* VITAL_FLAG_* */
  uint8_t battery;    /* % */
} VitalsPkt;

typedef struct { PktHeader h; } SosPkt;
typedef struct { PktHeader h; } FallCancelPkt;
typedef struct { PktHeader h; uint8_t code; } AlarmAckPkt;   /* code = AlarmCode of the card */

typedef struct {
  PktHeader h;
  uint8_t code;       /* AlarmCode */
  uint8_t severity;   /* Severity */
  uint8_t state;      /* AlarmState */
  uint8_t countdown;  /* seconds left (for ALARM_STATE_PENDING) */
  int16_t value_x10;  /* trigger value x10 (e.g. 3.4 g -> 34) */
} AlertPkt;

typedef struct {
  PktHeader h;
  int16_t  temp_x10;      /* °C x10 (INT16_MIN = none) */
  uint8_t  hum;           /* % (255 = none) */
  uint8_t  gas_level;     /* GasLevel */
  uint16_t gas_ratio_x1000;
  uint8_t  gps_fix;       /* 0/1 */
  uint8_t  sats;
  uint8_t  bat_helmet;    /* % (255 = unknown) */
  uint8_t  flags;         /* STATUS_FLAG_* */
  uint8_t  active_alarms; /* number of active alarms */
} StatusPkt;

typedef struct {
  PktHeader h;
  uint16_t acked_seq;
  uint8_t  acked_type;
} AckPkt;

/* Wi-Fi provisioning (watch -> helmet). Only accepted from the paired, encrypted peer.
 * Strings are NUL-terminated. Empty server / port 0 = keep the helmet's current value.
 * Flow: a helmet in setup mode hops channels 1-13 and sends STATUS with
 * STATUS_FLAG_SETUP on each channel. When the watch hears it (and the wearer agrees),
 * the watch sends WIFI_CONFIG every 500 ms until it gets an ACK. The helmet stays on a
 * channel for 5 s after any packet from the watch, saves the config, ACKs, and joins.
 * Other direction: a watch without Wi-Fi sends PKT_WIFI_REQUEST; a helmet with saved Wi-Fi
 * answers with PKT_WIFI_CONFIG (helmet -> watch); the watch asks the wearer, joins, and ACKs. */
typedef struct { PktHeader h; } WifiRequestPkt;
typedef struct {
  PktHeader h;
  char     ssid[33];
  char     password[65];
  char     server[40];      /* MQTT server IP or host name */
  uint16_t mqtt_port;
} WifiConfigPkt;

#pragma pack(pop)

/* ESP-NOW v1 payload limit is 250 bytes; all packets are far below it. */
#ifdef __cplusplus
static_assert(sizeof(WifiConfigPkt) <= 250, "packet too large");
#else
_Static_assert(sizeof(WifiConfigPkt) <= 250, "packet too large");
#endif
