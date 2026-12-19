#pragma once

#include <Arduino.h>
#include <Mesh.h>

/*------------ Frame Protocol --------------*/
#define FIRMWARE_VER_CODE 14

#ifndef FIRMWARE_BUILD_DATE
#define FIRMWARE_BUILD_DATE "3 Dec 2026"
#endif

#ifndef FIRMWARE_VERSION
#define FIRMWARE_VERSION "v1.19.0"
#endif

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
#include <InternalFileSystem.h>
#elif defined(RP2040_PLATFORM)
#include <LittleFS.h>
#elif defined(ESP32)
#include <SPIFFS.h>
#endif

#include "DataStore.h"
#include <helpers/CompanionNodePrefs.h>

#include <RTClib.h>
#include <helpers/ArduinoHelpers.h>
#include <helpers/BaseSerialInterface.h>
#include <helpers/IdentityStore.h>
#include <helpers/SimpleMeshTables.h>
#include <helpers/StaticPoolPacketManager.h>
#include <target.h>

/* ---------------------------------- CONFIGURATION ------------------------------------- */

#ifndef LORA_FREQ
#define LORA_FREQ 915.0
#endif
#ifndef LORA_BW
#define LORA_BW 250
#endif
#ifndef LORA_SF
#define LORA_SF 10
#endif
#ifndef LORA_CR
#define LORA_CR 5
#endif
#ifndef LORA_TX_POWER
#define LORA_TX_POWER 20
#endif
#ifndef MAX_LORA_TX_POWER
#define MAX_LORA_TX_POWER LORA_TX_POWER
#endif

#ifndef MAX_CONTACTS
#define MAX_CONTACTS 100
#endif

#ifndef OFFLINE_QUEUE_SIZE
#define OFFLINE_QUEUE_SIZE 16
#endif

#ifndef BLE_NAME_PREFIX
#define BLE_NAME_PREFIX "MeshCore-"
#endif

#include <helpers/BaseChatMesh.h>
#include <helpers/TransportKeyStore.h>
#include <helpers/MeshEventListener.h>
#include <helpers/AutoScope.h>
#include <helpers/CompanionPower.h>
#include <helpers/LowBattery.h>
#include <helpers/LouCompanion.h>
#include <helpers/WaitingMessages.h>
#include <helpers/TwoCopies.h>
#include <helpers/BlockList.h>
#include <helpers/PositionRounding.h>
#include <helpers/SosMessage.h>
#include <helpers/BootQuick.h>
#include <helpers/RegionSave.h>
#include <helpers/QuietNotify.h>
#include <helpers/MessageResend.h>
#include <helpers/RtcBackup.h>
#if defined(ESP32_PLATFORM) || defined(ESP32)
  #define POWER_FAMILY_HERE POWER_FAMILY_ESP32
#elif defined(NRF52_PLATFORM)
  #define POWER_FAMILY_HERE POWER_FAMILY_NRF52
#else
  #define POWER_FAMILY_HERE POWER_FAMILY_OTHER
#endif

/* -------------------------------------------------------------------------------------- */

#define REQ_TYPE_GET_STATUS             0x01 // same as _GET_STATS
#define REQ_TYPE_KEEP_ALIVE             0x02
#define REQ_TYPE_GET_TELEMETRY_DATA     0x03

struct AdvertPath {
  uint8_t pubkey_prefix[7];
  uint8_t path_len;
  char    name[32];
  uint32_t recv_timestamp;
  uint8_t path[MAX_PATH_SIZE];
};

class MyMesh : public BaseChatMesh, public DataStoreHost {
public:
  MyMesh(mesh::Radio &radio, mesh::RNG &rng, mesh::RTCClock &rtc, SimpleMeshTables &tables, DataStore& store);

  void begin();
  void startInterface(BaseSerialInterface &serial);
  void setListener(MeshEventListener* listener) { _listener = listener; }

  const char *getNodeName();
  NodePrefs *getNodePrefs();
  uint32_t getBLEPin();
  void setBLEPin(uint32_t active_pin);

  void loop();

  // lou: radio RX sleep at the level the power switches have in force (helpers/CompanionPower.h).
  // Cheap when nothing changed; asks the radio again after its parameters were set.
  void applyPowerRx(uint8_t rx_level);
  // lou: the lna.off power switch: the board's amplifier off while it is in force, and back on
  // afterwards when the switch found it on. A board with no amplifier to switch is never asked twice.
  void applyPowerLna(bool off_in_force);
  // lou: powers the radio off when its battery is nearly empty (helpers/LowBattery.h). Call every
  // loop turn; it reads the battery once a minute.
  void checkLowBattery();
  // lou: the waiting messages to a file before a power-off, and back at the next start.
  void saveWaitingMessages();
  void loadWaitingMessages();
  void emptyWaitingFile();
  void waitingLeftQueue(int position);
  // lou: the key and the settings in two copies each, looked at when the radio starts.
  void advertPosition(double& lat, double& lon) override { roundPosition(_prefs.lou_pos_round, &lat, &lon); }
  bool loadIdentityFromTwoCopies();
  void keepPrefsInTwoCopies();
  // lou: what the main loop knows and the `lou` command reports.
  void noteLouRuntime(bool pm_supported, bool wifi_active, bool usb_host, bool gps_fixing) {
    _lou_pm = pm_supported; _lou_wifi = wifi_active; _lou_usb = usb_host; _lou_gps = gps_fixing;
  }
  void handleCmdFrame(size_t len);

  void enterCLIRescue() override;
  void savePrefs() override {
    _prefs.node_lat = sensors.node_lat;
    _prefs.node_lon = sensors.node_lon;
    regionSaveWrite(_prefs, _prefs.lou_region_save, [this]() { return _store->savePrefs(_prefs); });   // lou: helpers/RegionSave.h
    _prefs.clearDirty();
  }

  // auto-scope (docs/auto_scope.md): ask the repeaters in earshot for their declared domain.
  // Nothing calls it yet; when to ask, and adopting the answer, are R6/A-04.
  void sendAutoScopeReq();
  void adoptAutoScope();
  bool autoScopeLearning() const { return AutoScope::learningActive(_prefs.default_scope_name[0] != 0, _prefs.default_scope_auto); }
  void dropAutoScope();
  void autoScopeLoop();
  uint32_t monoSecs() const;
  const AutoScopeTable& getAutoScopeHeard() const { return autoscope_heard; }

private:
  uint8_t _power_rx_applied = 0xFF;   // 0xFF: the radio has to be asked (again)
  bool _power_rx_ever = false;        // RX sleep was switched on at least once since start
  uint32_t _power_lna_checked = 0;    // millis() of the last look at the amplifier
  bool _power_lna_none = false;       // the board has no amplifier it can switch
  LowBattery _low_battery;
  WaitingLazySave _waiting_save;      // lou: `set waiting.save <minutes>` (helpers/WaitingMessages.h)
  QueueHandover _handover;            // the head of the queue stays until the app asks for the next
  WaitingRestored _restored;          // lou: restored at start, still in the file until the app takes them
  BlockList _blocked;                 // senders whose chat messages are thrown away
  SosLimiter _sos_limit, _sos_clear_limit;   // one alarm, one all-clear a minute
  bool sendOnSosChannel(const char* text);
  SosFixWait _sos_fix;                // an alarm without a position, waiting for a fix (L22-C10c)
  void sosFixLoop();
  void sosFixEnd();
  int sosBattery();
  ResendList _resends;                // private messages the radio tries again by itself
  void checkResends();
  void tellResend(uint8_t kind, uint32_t first_code, uint8_t attempt, uint32_t wait);
public:
  bool notifySilencedNow();   // for the screen's notify(), through lou_notify_silenced
private:
  void loadBlocked();
  void saveBlocked();
  bool _lou_pm = false, _lou_wifi = false, _lou_usb = false, _lou_gps = false;

protected:
  float getAirtimeBudgetFactor() const override;
  int getInterferenceThreshold() const override;
  bool getCADEnabled() const override;
  int getAGCResetInterval() const override {
    return ((int)_prefs.agc_reset_interval) * 4000;   // milliseconds
  }
  int calcRxDelay(float score, uint32_t air_time) const override;
  uint32_t getRetransmitDelay(const mesh::Packet *packet) override;
  uint32_t getDirectRetransmitDelay(const mesh::Packet *packet) override;
  uint8_t getExtraAckTransmitCount() const override;
  bool filterRecvFloodPacket(mesh::Packet* packet) override;
  bool allowPacketForward(const mesh::Packet* packet) override;

  void sendFloodScoped(const TransportKey& scope, mesh::Packet* pkt, uint32_t delay_millis);
  void sendFloodScoped(const ContactInfo& recipient, mesh::Packet* pkt, uint32_t delay_millis=0) override;
  void sendFloodScoped(const mesh::GroupChannel& channel, mesh::Packet* pkt, uint32_t delay_millis=0) override;

  void logRxRaw(float snr, float rssi, const uint8_t raw[], int len) override;
  void logRx(mesh::Packet* packet, int len, float score) override;
  bool isAutoAddEnabled() const override;
  bool shouldAutoAddContactType(uint8_t type) const override;
  bool shouldOverwriteWhenFull() const override;
  uint8_t getAutoAddMaxHops() const override;
  void onContactsFull() override;
  void onContactOverwrite(const uint8_t* pub_key) override;
  bool onContactPathRecv(ContactInfo& from, uint8_t* in_path, uint8_t in_path_len, uint8_t* out_path, uint8_t out_path_len, uint8_t extra_type, uint8_t* extra, uint8_t extra_len) override;
  void onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) override;
  void onContactPathUpdated(const ContactInfo &contact) override;
  ContactInfo* processAck(const uint8_t *data) override;
  void queueMessage(const ContactInfo &from, uint8_t txt_type, mesh::Packet *pkt, uint32_t sender_timestamp,
                    const uint8_t *extra, int extra_len, const char *text);

  void onMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                     const char *text) override;
  void onCommandDataRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                         const char *text) override;
  void onCLICommandRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                         const char *text, char* reply) override;
  void onSignedMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                           const uint8_t *sender_prefix, const char *text) override;
  void onChannelMessageRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint32_t timestamp,
                            const char *text) override;
  void onChannelDataRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint16_t data_type,
                         const uint8_t *data, size_t data_len) override;

  uint8_t onContactRequest(const ContactInfo &contact, uint32_t sender_timestamp, const uint8_t *data,
                           uint8_t len, uint8_t *reply) override;
  void onContactResponse(const ContactInfo &contact, const uint8_t *data, uint8_t len) override;
  void onControlDataRecv(mesh::Packet *packet) override;
  void onRawDataRecv(mesh::Packet *packet) override;
  void onTraceRecv(mesh::Packet *packet, uint32_t tag, uint32_t auth_code, uint8_t flags,
                   const uint8_t *path_snrs, const uint8_t *path_hashes, uint8_t path_len) override;

  uint32_t calcFloodTimeoutMillisFor(uint32_t pkt_airtime_millis) const override;
  uint32_t calcDirectTimeoutMillisFor(uint32_t pkt_airtime_millis, uint8_t path_len) const override;
  void onSendTimeout() override;

  // DataStoreHost methods
  bool onContactLoaded(const ContactInfo& contact) override { return addContact(contact); }
  bool getContactForSave(uint32_t idx, ContactInfo& contact) override { return getContactByIdx(idx, contact); }
  bool onChannelLoaded(uint8_t channel_idx, const ChannelDetails& ch) override { return setChannel(channel_idx, ch); }
  bool getChannelForSave(uint8_t channel_idx, ChannelDetails& ch) override { return getChannel(channel_idx, ch); }

  void clearPendingReqs() {
    pending_login = pending_status = pending_telemetry = pending_discovery = pending_req = 0;
  }

public:
#if ENV_INCLUDE_GPS == 1
  void applyGpsPrefs() {
    if (_prefs.gps_interval > 0 &&
        sensors.getSettingByKey("gps_interval") != nullptr) {
      char interval[11];
      snprintf(interval, sizeof(interval), "%lu", (unsigned long)_prefs.gps_interval);
      sensors.setSettingValue("gps_interval", interval);
    }
    _prefs.getGpsPrefs()->apply(sensors);
  }
#endif

  // To check if there is pending work
  bool hasPendingWork() const;

private:
  void writeOKFrame();
  void writeErrFrame(uint8_t err_code);
  void writeDisabledFrame();
  void writeContactRespFrame(uint8_t code, const ContactInfo &contact);
  void updateContactFromFrame(ContactInfo &contact, uint32_t& last_mod, const uint8_t *frame, int len);
  void addToOfflineQueue(const uint8_t frame[], int len);
  int getFromOfflineQueue(uint8_t frame[]);
  int getBlobByKey(const uint8_t key[], int key_len, uint8_t dest_buf[]) override { 
    return _store->getBlobByKey(key, key_len, dest_buf);
  }
  bool putBlobByKey(const uint8_t key[], int key_len, const uint8_t src_buf[], int len) override {
    return _store->putBlobByKey(key, key_len, src_buf, len);
  }

  void checkCLIRescueCmd();
  bool handleCommand(const char* text, uint32_t sender_timestamp, char* reply);
  void checkSerialInterface();
  bool isValidClientRepeatFreq(uint32_t f) const;

  // helpers, short-cuts
  void saveChannels() { _store->saveChannels(this); }
  void saveContacts();

  DataStore* _store;
  NodePrefs _prefs;
  uint32_t pending_login;
  uint32_t pending_status;
  uint32_t pending_telemetry, pending_discovery;   // pending _TELEMETRY_REQ
  uint32_t pending_req;   // pending _BINARY_REQ
  BaseSerialInterface *_serial;
  MeshEventListener* _listener;

  ContactsIterator _iter;
  uint32_t _iter_filter_since;
  uint32_t _most_recent_lastmod;
  uint32_t _active_ble_pin;
  bool _iter_started;
  bool _cli_rescue;
  bool send_unscoped;   // force un-scoped flood (instead of using send_scope)
  char cli_command[80];
  char reply_buf[166];
  uint8_t app_target_ver;
  uint8_t *sign_data;
  uint32_t sign_data_len;
  unsigned long dirty_contacts_expiry;
  // auto-scope learning (docs/auto_scope.md). Seconds are monoSecs(): counted from boot, never set.
  unsigned long autoscope_ask_at;     // millis of the one request after boot, 0 = done
  unsigned long autoscope_asked_at;   // millis of the last request, 0 = never ('<auto>' asks at most once a minute)
  uint32_t autoscope_last_heard;      // a reply was last heard (or boot)
  uint32_t autoscope_last_relay;      // a relayed packet was last heard, 0 = never
  uint8_t autoscope_misses;           // tagged sends in a row with no repeat
  uint8_t autoscope_pending_hash[MAX_HASH_SIZE];
  unsigned long autoscope_pending_until;   // millis: a repeat of that send is awaited until then, 0 = none
  uint16_t autoscope_blocked_fp;      // dropped after misses: not taken again ...
  uint32_t autoscope_blocked_until;   // ... before this
  bool autoscope_save_due;
  unsigned long autoscope_saved_at;   // millis of the last save of a learned change, 0 = never

  TransportKey send_scope;

  uint8_t cmd_frame[MAX_FRAME_SIZE + 1];
  uint8_t out_frame[MAX_FRAME_SIZE + 1];
  CayenneLPP telemetry;

  struct Frame {
    uint8_t len;
    uint8_t buf[MAX_FRAME_SIZE];

    bool isChannelMsg() const;
  };
  int offline_queue_len;
  Frame offline_queue[OFFLINE_QUEUE_SIZE];

  struct AckTableEntry {
    unsigned long msg_sent;
    uint32_t ack;
    ContactInfo* contact;
  };
  #define EXPECTED_ACK_TABLE_SIZE 8
  AckTableEntry expected_ack_table[EXPECTED_ACK_TABLE_SIZE]; // circular table
  int next_ack_idx;

  #define ADVERT_PATH_TABLE_SIZE   16
  AdvertPath advert_paths[ADVERT_PATH_TABLE_SIZE]; // circular table
  AutoScopeTable autoscope_heard;   // auto-scope replies heard, including other companions' exchanges
};

extern MyMesh the_mesh;
