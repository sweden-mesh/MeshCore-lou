#include "MyMesh.h"

#include <Arduino.h> // needed for PlatformIO
#ifdef ENABLE_WIFI_INTERFACE
#include <WiFi.h>
#endif
#include <Mesh.h>

#define CMD_APP_START                 1
#define CMD_SEND_TXT_MSG              2
#define CMD_SEND_CHANNEL_TXT_MSG      3
#define CMD_GET_CONTACTS              4 // with optional 'since' (for efficient sync)
#define CMD_GET_DEVICE_TIME           5
#define CMD_SET_DEVICE_TIME           6
#define CMD_SEND_SELF_ADVERT          7
#define CMD_SET_ADVERT_NAME           8
#define CMD_ADD_UPDATE_CONTACT        9
#define CMD_SYNC_NEXT_MESSAGE         10
#define CMD_SET_RADIO_PARAMS          11
#define CMD_SET_RADIO_TX_POWER        12
#define CMD_RESET_PATH                13
#define CMD_SET_ADVERT_LATLON         14
#define CMD_REMOVE_CONTACT            15
#define CMD_SHARE_CONTACT             16
#define CMD_EXPORT_CONTACT            17
#define CMD_IMPORT_CONTACT            18
#define CMD_REBOOT                    19
#define CMD_GET_BATT_AND_STORAGE      20   // was CMD_GET_BATTERY_VOLTAGE
#define CMD_SET_TUNING_PARAMS         21
#define CMD_DEVICE_QUERY              22
#define CMD_EXPORT_PRIVATE_KEY        23
#define CMD_IMPORT_PRIVATE_KEY        24
#define CMD_SEND_RAW_DATA             25
#define CMD_SEND_LOGIN                26
#define CMD_SEND_STATUS_REQ           27
#define CMD_HAS_CONNECTION            28
#define CMD_LOGOUT                    29 // 'Disconnect'
#define CMD_GET_CONTACT_BY_KEY        30
#define CMD_GET_CHANNEL               31
#define CMD_SET_CHANNEL               32
#define CMD_SIGN_START                33
#define CMD_SIGN_DATA                 34
#define CMD_SIGN_FINISH               35
#define CMD_SEND_TRACE_PATH           36
#define CMD_SET_DEVICE_PIN            37
#define CMD_SET_OTHER_PARAMS          38
#define CMD_SEND_TELEMETRY_REQ        39  // can deprecate this
#define CMD_GET_CUSTOM_VARS           40
#define CMD_SET_CUSTOM_VAR            41
#define CMD_GET_ADVERT_PATH           42
#define CMD_GET_TUNING_PARAMS         43
// NOTE: CMD range 44..49 parked, potentially for WiFi operations
#define CMD_SEND_BINARY_REQ           50
#define CMD_FACTORY_RESET             51
#define CMD_SEND_PATH_DISCOVERY_REQ   52
#define CMD_SET_FLOOD_SCOPE_KEY       54   // v8+
#define CMD_SEND_CONTROL_DATA         55   // v8+
#define CMD_GET_STATS                 56   // v8+, second byte is stats type
#define CMD_SEND_ANON_REQ             57
#define CMD_SET_AUTOADD_CONFIG        58
#define CMD_GET_AUTOADD_CONFIG        59
#define CMD_GET_ALLOWED_REPEAT_FREQ   60
#define CMD_SET_PATH_HASH_MODE        61
#define CMD_SEND_CHANNEL_DATA         62
#define CMD_SET_DEFAULT_FLOOD_SCOPE   63
#define CMD_GET_DEFAULT_FLOOD_SCOPE   64
#define CMD_SEND_RAW_PACKET           65
#define CMD_RUN_CLI_COMMAND           66  // v14+

// Stats sub-types for CMD_GET_STATS
#define STATS_TYPE_CORE               0
#define STATS_TYPE_RADIO              1
#define STATS_TYPE_PACKETS             2

#define RESP_CODE_OK                  0
#define RESP_CODE_ERR                 1
#define RESP_CODE_CONTACTS_START      2  // first reply to CMD_GET_CONTACTS
#define RESP_CODE_CONTACT             3  // multiple of these (after CMD_GET_CONTACTS)
#define RESP_CODE_END_OF_CONTACTS     4  // last reply to CMD_GET_CONTACTS
#define RESP_CODE_SELF_INFO           5  // reply to CMD_APP_START
#define RESP_CODE_SENT                6  // reply to CMD_SEND_TXT_MSG
#define RESP_CODE_CONTACT_MSG_RECV    7  // a reply to CMD_SYNC_NEXT_MESSAGE (ver < 3)
#define RESP_CODE_CHANNEL_MSG_RECV    8  // a reply to CMD_SYNC_NEXT_MESSAGE (ver < 3)
#define RESP_CODE_CURR_TIME           9  // a reply to CMD_GET_DEVICE_TIME
#define RESP_CODE_NO_MORE_MESSAGES    10 // a reply to CMD_SYNC_NEXT_MESSAGE
#define RESP_CODE_EXPORT_CONTACT      11
#define RESP_CODE_BATT_AND_STORAGE    12 // a reply to a CMD_GET_BATT_AND_STORAGE
#define RESP_CODE_DEVICE_INFO         13 // a reply to CMD_DEVICE_QUERY
#define RESP_CODE_PRIVATE_KEY         14 // a reply to CMD_EXPORT_PRIVATE_KEY
#define RESP_CODE_DISABLED            15
#define RESP_CODE_CONTACT_MSG_RECV_V3 16 // a reply to CMD_SYNC_NEXT_MESSAGE (ver >= 3)
#define RESP_CODE_CHANNEL_MSG_RECV_V3 17 // a reply to CMD_SYNC_NEXT_MESSAGE (ver >= 3)
#define RESP_CODE_CHANNEL_INFO        18 // a reply to CMD_GET_CHANNEL
#define RESP_CODE_SIGN_START          19
#define RESP_CODE_SIGNATURE           20
#define RESP_CODE_CUSTOM_VARS         21
#define RESP_CODE_ADVERT_PATH         22
#define RESP_CODE_TUNING_PARAMS       23
#define RESP_CODE_STATS               24   // v8+, second byte is stats type
#define RESP_CODE_AUTOADD_CONFIG      25
#define RESP_ALLOWED_REPEAT_FREQ      26
#define RESP_CODE_CHANNEL_DATA_RECV   27
#define RESP_CODE_DEFAULT_FLOOD_SCOPE 28
#define RESP_CODE_CLI_REPLY           29  // v14+, a reply to CMD_RUN_CLI_COMMAND

#define MAX_CHANNEL_DATA_LENGTH       (MAX_FRAME_SIZE - 9)

#define SEND_TIMEOUT_BASE_MILLIS        500
#define FLOOD_SEND_TIMEOUT_FACTOR       16.0f
#define DIRECT_SEND_PERHOP_FACTOR       6.0f
#define DIRECT_SEND_PERHOP_EXTRA_MILLIS 250
#define LAZY_CONTACTS_WRITE_DELAY       5000

#define PUBLIC_GROUP_PSK                "izOH6cXN6mrJ5e26oRXNcg=="

// these are _pushed_ to client app at any time
#define PUSH_CODE_ADVERT                0x80
#define PUSH_CODE_PATH_UPDATED          0x81
#define PUSH_CODE_SEND_CONFIRMED        0x82
#define PUSH_CODE_MSG_WAITING           0x83
#define PUSH_CODE_RAW_DATA              0x84
#define PUSH_CODE_LOGIN_SUCCESS         0x85
#define PUSH_CODE_LOGIN_FAIL            0x86
#define PUSH_CODE_STATUS_RESPONSE       0x87
#define PUSH_CODE_LOG_RX_DATA           0x88
#define PUSH_CODE_TRACE_DATA            0x89
#define PUSH_CODE_NEW_ADVERT            0x8A
#define PUSH_CODE_TELEMETRY_RESPONSE    0x8B
#define PUSH_CODE_BINARY_RESPONSE       0x8C
#define PUSH_CODE_PATH_DISCOVERY_RESPONSE 0x8D
#define PUSH_CODE_CONTROL_DATA          0x8E   // v8+
#define PUSH_CODE_CONTACT_DELETED       0x8F // used to notify client app of deleted contact when overwriting oldest
#define PUSH_CODE_LOU_RESEND            0xC8 // lou: what became of a message the radio tries again (helpers/MessageResend.h)
#define PUSH_CODE_CONTACTS_FULL         0x90 // used to notify client app that contacts storage is full

#define ERR_CODE_UNSUPPORTED_CMD        1
#define ERR_CODE_NOT_FOUND              2
#define ERR_CODE_TABLE_FULL             3
#define ERR_CODE_BAD_STATE              4
#define ERR_CODE_FILE_IO_ERROR          5
#define ERR_CODE_ILLEGAL_ARG            6

#define MAX_SIGN_DATA_LEN               (8 * 1024) // 8K

// Auto-add config bitmask
// Bit 0: If set, overwrite oldest non-favourite contact when contacts file is full
// Bits 1-4: these indicate which contact types to auto-add when manual_contact_mode = 0x01
#define AUTO_ADD_OVERWRITE_OLDEST (1 << 0)  // 0x01 - overwrite oldest non-favourite when full
#define AUTO_ADD_CHAT             (1 << 1)  // 0x02 - auto-add Chat (Companion) (ADV_TYPE_CHAT)
#define AUTO_ADD_REPEATER         (1 << 2)  // 0x04 - auto-add Repeater (ADV_TYPE_REPEATER)
#define AUTO_ADD_ROOM_SERVER      (1 << 3)  // 0x08 - auto-add Room Server (ADV_TYPE_ROOM)
#define AUTO_ADD_SENSOR           (1 << 4)  // 0x10 - auto-add Sensor (ADV_TYPE_SENSOR)

void MyMesh::writeOKFrame() {
  uint8_t buf[1];
  buf[0] = RESP_CODE_OK;
  _serial->writeFrame(buf, 1);
}
void MyMesh::writeErrFrame(uint8_t err_code) {
  uint8_t buf[2];
  buf[0] = RESP_CODE_ERR;
  buf[1] = err_code;
  _serial->writeFrame(buf, 2);
}

void MyMesh::writeDisabledFrame() {
  uint8_t buf[1];
  buf[0] = RESP_CODE_DISABLED;
  _serial->writeFrame(buf, 1);
}

void MyMesh::writeContactRespFrame(uint8_t code, const ContactInfo &contact) {
  int i = 0;
  out_frame[i++] = code;
  memcpy(&out_frame[i], contact.id.pub_key, PUB_KEY_SIZE);
  i += PUB_KEY_SIZE;
  out_frame[i++] = contact.type;
  out_frame[i++] = contact.flags;
  out_frame[i++] = contact.out_path_len;
  memcpy(&out_frame[i], contact.out_path, MAX_PATH_SIZE);
  i += MAX_PATH_SIZE;
  StrHelper::strzcpy((char *)&out_frame[i], contact.name, 32);
  i += 32;
  memcpy(&out_frame[i], &contact.last_advert_timestamp, 4);
  i += 4;
  memcpy(&out_frame[i], &contact.gps_lat, 4);
  i += 4;
  memcpy(&out_frame[i], &contact.gps_lon, 4);
  i += 4;
  memcpy(&out_frame[i], &contact.lastmod, 4);
  i += 4;
  _serial->writeFrame(out_frame, i);
}

void MyMesh::updateContactFromFrame(ContactInfo &contact, uint32_t& last_mod, const uint8_t *frame, int len) {
  int i = 0;
  uint8_t code = frame[i++]; // eg. CMD_ADD_UPDATE_CONTACT
  memcpy(contact.id.pub_key, &frame[i], PUB_KEY_SIZE);
  i += PUB_KEY_SIZE;
  contact.type = frame[i++];
  contact.flags = frame[i++];
  contact.out_path_len = frame[i++];
  memcpy(contact.out_path, &frame[i], MAX_PATH_SIZE);
  i += MAX_PATH_SIZE;
  memcpy(contact.name, &frame[i], 32);
  contact.name[sizeof(contact.name) - 1] = 0;   // the app is not trusted to NUL-terminate
  i += 32;
  memcpy(&contact.last_advert_timestamp, &frame[i], 4);
  i += 4;
  if (len >= i + 8) { // optional fields
    memcpy(&contact.gps_lat, &frame[i], 4);
    i += 4;
    memcpy(&contact.gps_lon, &frame[i], 4);
    i += 4;
    if (len >= i + 4) {
      memcpy(&last_mod, &frame[i], 4);
    }
  }
}

bool MyMesh::Frame::isChannelMsg() const {
  return buf[0] == RESP_CODE_CHANNEL_MSG_RECV || buf[0] == RESP_CODE_CHANNEL_MSG_RECV_V3 ||
         buf[0] == RESP_CODE_CHANNEL_DATA_RECV;
}

void MyMesh::addToOfflineQueue(const uint8_t frame[], int len) {
  _waiting_save.changed(millis(), _prefs.lou_waiting_save);   // lou
  if (offline_queue_len >= OFFLINE_QUEUE_SIZE) {
    MESH_DEBUG_PRINTLN("WARN: offline_queue is full!");
    int pos = 0;
    while (pos < offline_queue_len) {
      if (offline_queue[pos].isChannelMsg()) {
        _handover.removed(pos);   // lou: if it was the one handed out, the new head is not
        for (int i = pos; i < offline_queue_len - 1; i++) { // delete oldest channel msg from queue
          offline_queue[i] = offline_queue[i + 1];
        }
        waitingLeftQueue(pos);    // lou (L22-X30)
        MESH_DEBUG_PRINTLN("INFO: removed oldest channel message from queue.");
        offline_queue[offline_queue_len - 1].len = len;
        memcpy(offline_queue[offline_queue_len - 1].buf, frame, len);
        return;
      }
      pos++;
    }
    MESH_DEBUG_PRINTLN("INFO: no channel messages to remove from queue.");
  } else {
    offline_queue[offline_queue_len].len = len;
    memcpy(offline_queue[offline_queue_len].buf, frame, len);
    offline_queue_len++;
  }
}

int MyMesh::getFromOfflineQueue(uint8_t frame[]) {
  if (offline_queue_len > 0) {         // check offline queue
    _waiting_save.changed(millis(), _prefs.lou_waiting_save);   // lou
    size_t len = offline_queue[0].len; // take from top of queue
    memcpy(frame, offline_queue[0].buf, len);

    offline_queue_len--;
    for (int i = 0; i < offline_queue_len; i++) { // delete top item from queue
      offline_queue[i] = offline_queue[i + 1];
    }
    waitingLeftQueue(0);   // lou (L22-X30)
    return len;
  }
  return 0; // queue is empty
}

float MyMesh::getAirtimeBudgetFactor() const {
  return _prefs.airtime_factor;
}

int MyMesh::getInterferenceThreshold() const {
  return _prefs.interference_threshold;
}
bool MyMesh::getCADEnabled() const {
  return _prefs.cad_enabled;
}

int MyMesh::calcRxDelay(float score, uint32_t air_time) const {
  if (_prefs.rx_delay_base <= 0.0f) return 0;
  return (int)((pow(_prefs.rx_delay_base, 0.85f - score) - 1.0) * air_time);
}

uint32_t MyMesh::getRetransmitDelay(const mesh::Packet *packet) {
  uint32_t t = (_radio->getEstAirtimeFor(packet->getPathByteLen() + packet->payload_len + 2) * _prefs.tx_delay_factor);
  return getRNG()->nextInt(0, 5*t + 1);
}
uint32_t MyMesh::getDirectRetransmitDelay(const mesh::Packet *packet) {
  uint32_t t = (_radio->getEstAirtimeFor(packet->getPathByteLen() + packet->payload_len + 2) * _prefs.direct_tx_delay_factor);
  return getRNG()->nextInt(0, 5*t + 1);
}

uint8_t MyMesh::getExtraAckTransmitCount() const {
  return _prefs.multi_acks;
}

void MyMesh::logRxRaw(float snr, float rssi, const uint8_t raw[], int len) {
  if (_serial->isConnected() && len + 3 <= MAX_FRAME_SIZE) {
    int i = 0;
    out_frame[i++] = PUSH_CODE_LOG_RX_DATA;
    out_frame[i++] = (int8_t)(snr * 4);
    out_frame[i++] = (int8_t)(rssi);
    memcpy(&out_frame[i], raw, len);
    i += len;

    _serial->writeFrame(out_frame, i);
  }
}

bool MyMesh::isAutoAddEnabled() const {
  return (_prefs.manual_add_contacts & 1) == 0;
}

bool MyMesh::shouldAutoAddContactType(uint8_t contact_type) const {
  if ((_prefs.manual_add_contacts & 1) == 0) {
    return true;
  }

  uint8_t type_bit = 0;
  switch (contact_type) {
    case ADV_TYPE_CHAT:
      type_bit = AUTO_ADD_CHAT;
      break;
    case ADV_TYPE_REPEATER:
      type_bit = AUTO_ADD_REPEATER;
      break;
    case ADV_TYPE_ROOM:
      type_bit = AUTO_ADD_ROOM_SERVER;
      break;
    case ADV_TYPE_SENSOR:
      type_bit = AUTO_ADD_SENSOR;
      break;
    default:
      return false;  // Unknown type, don't auto-add
  }

  return (_prefs.autoadd_config & type_bit) != 0;
}

bool MyMesh::shouldOverwriteWhenFull() const {
  return (_prefs.autoadd_config & AUTO_ADD_OVERWRITE_OLDEST) != 0;
}

uint8_t MyMesh::getAutoAddMaxHops() const {
  return _prefs.autoadd_max_hops;
}

void MyMesh::onContactOverwrite(const uint8_t* pub_key) {
    _store->deleteBlobByKey(pub_key, PUB_KEY_SIZE); // delete from storage
  if (_serial && _serial->isConnected()) {
    out_frame[0] = PUSH_CODE_CONTACT_DELETED;
    memcpy(&out_frame[1], pub_key, PUB_KEY_SIZE);
    _serial->writeFrame(out_frame, 1 + PUB_KEY_SIZE);
  }
}

void MyMesh::onContactsFull() {
  if (_serial && _serial->isConnected()) {
    out_frame[0] = PUSH_CODE_CONTACTS_FULL;
    _serial->writeFrame(out_frame, 1);
  }
}

void MyMesh::onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) {
  if (_serial->isConnected()) {
    if (is_new) {
      writeContactRespFrame(PUSH_CODE_NEW_ADVERT, contact);
    } else {
      out_frame[0] = PUSH_CODE_ADVERT;
      memcpy(&out_frame[1], contact.id.pub_key, PUB_KEY_SIZE);
      _serial->writeFrame(out_frame, 1 + PUB_KEY_SIZE);
    }
  }

  // add inbound-path to mem cache
  if (path && mesh::Packet::isValidPathLen(path_len)) {  // check path is valid
    AdvertPath* p = advert_paths;
    uint32_t oldest = 0xFFFFFFFF;
    for (int i = 0; i < ADVERT_PATH_TABLE_SIZE; i++) {   // check if already in table, otherwise evict oldest
      if (memcmp(advert_paths[i].pubkey_prefix, contact.id.pub_key, sizeof(AdvertPath::pubkey_prefix)) == 0) {
        p = &advert_paths[i];   // found
        break;
      }
      if (advert_paths[i].recv_timestamp < oldest) {
        oldest = advert_paths[i].recv_timestamp;
        p = &advert_paths[i];
      }
    }

    memcpy(p->pubkey_prefix, contact.id.pub_key, sizeof(p->pubkey_prefix));
    strcpy(p->name, contact.name);
    p->recv_timestamp = getRTCClock()->getCurrentTime();
    p->path_len = mesh::Packet::copyPath(p->path, path, path_len);
  }

  if (_listener) _listener->onDiscoveredContact(contact, is_new, path_len, path);

  if (!is_new) dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY); // only schedule lazy write for contacts that are in contacts[]
}

void MyMesh::onContactPathUpdated(const ContactInfo &contact) {
  out_frame[0] = PUSH_CODE_PATH_UPDATED;
  memcpy(&out_frame[1], contact.id.pub_key, PUB_KEY_SIZE);
  _serial->writeFrame(out_frame, 1 + PUB_KEY_SIZE); // NOTE: app may not be connected

  dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
}

ContactInfo*  MyMesh::processAck(const uint8_t *data) {
  if (_listener) {
    uint32_t ack_crc;
    memcpy(&ack_crc, data, 4);
    _listener->onACKRecv(ack_crc);
  }
  // lou: a confirmation for any attempt of a message the radio tries again ends the trying, and
  // the app hears of it under the code it was given when it sent.
  uint32_t heard_code, first_code;
  memcpy(&heard_code, data, 4);
  if (_resends.confirmed(heard_code, &first_code)) {
    // The time and the contact come from the stock table's entry for the first attempt; a message
    // that many newer sends pushed out of that table is confirmed all the same, with no time.
    ContactInfo* contact = NULL;
    uint32_t trip_time = 0;
    for (int i = 0; i < EXPECTED_ACK_TABLE_SIZE; i++) {
      if (expected_ack_table[i].ack != first_code) continue;
      trip_time = _ms->getMillis() - expected_ack_table[i].msg_sent;
      contact = expected_ack_table[i].contact;
      expected_ack_table[i].ack = 0;
      break;
    }
    out_frame[0] = PUSH_CODE_SEND_CONFIRMED;
    memcpy(&out_frame[1], &first_code, 4);
    memcpy(&out_frame[5], &trip_time, 4);
    _serial->writeFrame(out_frame, 9);
    if (contact) return contact;
  }
  // see if matches any in a table
  for (int i = 0; i < EXPECTED_ACK_TABLE_SIZE; i++) {
    if (memcmp(data, &expected_ack_table[i].ack, 4) == 0) { // got an ACK from recipient
      out_frame[0] = PUSH_CODE_SEND_CONFIRMED;
      memcpy(&out_frame[1], data, 4);
      uint32_t trip_time = _ms->getMillis() - expected_ack_table[i].msg_sent;
      memcpy(&out_frame[5], &trip_time, 4);
      _serial->writeFrame(out_frame, 9);

      // NOTE: the same ACK can be received multiple times!
      expected_ack_table[i].ack = 0; // clear expected hash, now that we have received ACK
      return expected_ack_table[i].contact;
    }
  }
  return checkConnectionsAck(data);
}

void MyMesh::queueMessage(const ContactInfo &from, uint8_t txt_type, mesh::Packet *pkt,
                          uint32_t sender_timestamp, const uint8_t *extra, int extra_len, const char *text) {
  int i = 0;
  if (app_target_ver >= 3) {
    out_frame[i++] = RESP_CODE_CONTACT_MSG_RECV_V3;
    out_frame[i++] = (int8_t)(pkt->getSNR() * 4);
    out_frame[i++] = 0; // reserved1
    out_frame[i++] = 0; // reserved2
  } else {
    out_frame[i++] = RESP_CODE_CONTACT_MSG_RECV;
  }
  memcpy(&out_frame[i], from.id.pub_key, 6);
  i += 6; // just 6-byte prefix
  uint8_t path_len = out_frame[i++] = pkt->isRouteFlood() ? pkt->path_len : 0xFF;
  out_frame[i++] = txt_type;
  memcpy(&out_frame[i], &sender_timestamp, 4);
  i += 4;
  if (extra_len > 0) {
    memcpy(&out_frame[i], extra, extra_len);
    i += extra_len;
  }
  int tlen = strlen(text); // TODO: UTF-8 ??
  if (i + tlen > MAX_FRAME_SIZE) {
    tlen = MAX_FRAME_SIZE - i;
  }
  memcpy(&out_frame[i], text, tlen);
  i += tlen;
  addToOfflineQueue(out_frame, i);

  if (_serial->isConnected()) {
    uint8_t frame[1];
    frame[0] = PUSH_CODE_MSG_WAITING; // send push 'tickle'
    _serial->writeFrame(frame, 1);
  }

  if (_listener) {
    _listener->onMessageRecv(pkt, from, txt_type, sender_timestamp, text);
    _listener->onQueueSizeChanged(offline_queue_len);
  }
}

bool MyMesh::filterRecvFloodPacket(mesh::Packet* packet) {
  // REVISIT: try to determine which Region (from transport_codes[1]) that Sender is indicating for replies/responses
  //    if unknown, fallback to finding Region from transport_codes[0], the 'scope' used by Sender
  return false;
}

bool MyMesh::allowPacketForward(const mesh::Packet* packet) {
  return _prefs.isRepeatEn();
}

void MyMesh::sendFloodScoped(const TransportKey& scope, mesh::Packet* pkt, uint32_t delay_millis) {
  if (scope.isNull()) {
    sendFlood(pkt, delay_millis, _prefs.path_hash_mode + 1);
  } else {
    // tagged with a learned region: does any repeater pass it on? (the miss-drop, docs/auto_scope.md)
    if (autoscope_pending_until == 0 && _prefs.default_scope_auto == AUTOSCOPE_DEFS_LEARNED
        && memcmp(scope.key, _prefs.default_scope_key, sizeof(scope.key)) == 0) {
      pkt->calculatePacketHash(autoscope_pending_hash);
      autoscope_pending_until = futureMillis(delay_millis + AUTOSCOPE_MISS_WAIT_MILLIS);
    }
    uint16_t codes[2];
    codes[0] = scope.calcTransportCode(pkt);
    codes[1] = 0;  // REVISIT: set to 'home' Region, for sender/return region?
    sendFlood(pkt, codes, delay_millis, _prefs.path_hash_mode + 1);
  }
}

void MyMesh::sendFloodScoped(const ContactInfo& recipient, mesh::Packet* pkt, uint32_t delay_millis) {
  // TODO: dynamic send_scope, depending on recipient and current 'home' Region
  if (send_unscoped) {
    sendFlood(pkt, delay_millis, _prefs.path_hash_mode + 1);  // app has explicitly requested un-scoped
  } else {
    TransportKey default_scope;
    memcpy(&default_scope.key, _prefs.default_scope_key, sizeof(default_scope.key));

    auto scope = send_scope.isNull() ? &default_scope : &send_scope;
    sendFloodScoped(*scope, pkt, delay_millis);
  }
}
void MyMesh::sendFloodScoped(const mesh::GroupChannel& channel, mesh::Packet* pkt, uint32_t delay_millis) {
  // TODO: have per-channel send_scope
  if (send_unscoped) {
    sendFlood(pkt, delay_millis, _prefs.path_hash_mode + 1);  // app has explicitly requested un-scoped
  } else {
    TransportKey default_scope;
    memcpy(&default_scope.key, _prefs.default_scope_key, sizeof(default_scope.key));

    auto scope = send_scope.isNull() ? &default_scope : &send_scope;
    sendFloodScoped(*scope, pkt, delay_millis);
  }
}

void MyMesh::onMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                           const char *text) {
  markConnectionActive(from); // in case this is from a server, and we have a connection
  if (_blocked.blocksKey(from.id.pub_key, PUB_KEY_SIZE)) return;   // lou: a blocked sender's chat text
  queueMessage(from, TXT_TYPE_PLAIN, pkt, sender_timestamp, NULL, 0, text);
}

void MyMesh::onCommandDataRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp, const char *text) {
  markConnectionActive(from); // in case this is from a server, and we have a connection
  queueMessage(from, TXT_TYPE_CLI_DATA, pkt, sender_timestamp, NULL, 0, text);
}

void MyMesh::onCLICommandRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                               const char *text, char* reply) {
  markConnectionActive(from); // in case this is from a server, and we have a connection
  if (from.isRemoteCLIAllowed()) {
    if (!handleCommand(text, sender_timestamp, reply)) {
      strcat(reply, "Unknown command");   // reply may have cmd prefix from 'text'
    }
  } else {
    queueMessage(from, TXT_TYPE_CLI_COMMAND, pkt, sender_timestamp, NULL, 0, text);
  }
}

void MyMesh::onSignedMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                                 const uint8_t *sender_prefix, const char *text) {
  markConnectionActive(from);
  // from.sync_since change needs to be persisted
  dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
  if (_blocked.blocksKey(from.id.pub_key, PUB_KEY_SIZE)) return;   // lou
  queueMessage(from, TXT_TYPE_SIGNED_PLAIN, pkt, sender_timestamp, sender_prefix, 4, text);
}

void MyMesh::onChannelMessageRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint32_t timestamp,
                                  const char *text) {
  if (_blocked.blocksGroupText(text)) return;   // lou: written under a blocked name
  int i = 0;
  if (app_target_ver >= 3) {
    out_frame[i++] = RESP_CODE_CHANNEL_MSG_RECV_V3;
    out_frame[i++] = (int8_t)(pkt->getSNR() * 4);
    out_frame[i++] = 0; // reserved1
    out_frame[i++] = 0; // reserved2
  } else {
    out_frame[i++] = RESP_CODE_CHANNEL_MSG_RECV;
  }

  uint8_t channel_idx = findChannelIdx(channel);
  out_frame[i++] = channel_idx;
  uint8_t path_len = out_frame[i++] = pkt->isRouteFlood() ? pkt->path_len : 0xFF;

  out_frame[i++] = TXT_TYPE_PLAIN;
  memcpy(&out_frame[i], &timestamp, 4);
  i += 4;
  int tlen = strlen(text); // TODO: UTF-8 ??
  if (i + tlen > MAX_FRAME_SIZE) {
    tlen = MAX_FRAME_SIZE - i;
  }
  memcpy(&out_frame[i], text, tlen);
  i += tlen;
  addToOfflineQueue(out_frame, i);

  if (_serial->isConnected()) {
    uint8_t frame[1];
    frame[0] = PUSH_CODE_MSG_WAITING; // send push 'tickle'
    _serial->writeFrame(frame, 1);
  }
  if (_listener) {
    // Get the channel name from the channel index
    ChannelDetails channel_details;
    if (!getChannel(channel_idx, channel_details)) {
      strcpy(channel_details.name, "Unknown");
    }
    _listener->onChannelMessageRecv(pkt, channel_details, text);
    _listener->onQueueSizeChanged(offline_queue_len);
  }
}

void MyMesh::onChannelDataRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint16_t data_type,
                               const uint8_t *data, size_t data_len) {
  if (data_len > MAX_CHANNEL_DATA_LENGTH) {
    MESH_DEBUG_PRINTLN("onChannelDataRecv: dropping payload_len=%d exceeds frame limit=%d",
                       (uint32_t)data_len, (uint32_t)MAX_CHANNEL_DATA_LENGTH);
    return;
  }

  int i = 0;
  out_frame[i++] = RESP_CODE_CHANNEL_DATA_RECV;
  out_frame[i++] = (int8_t)(pkt->getSNR() * 4);
  out_frame[i++] = 0; // reserved1
  out_frame[i++] = 0; // reserved2

  uint8_t channel_idx = findChannelIdx(channel);
  out_frame[i++] = channel_idx;
  out_frame[i++] = pkt->isRouteFlood() ? pkt->path_len : 0xFF;
  out_frame[i++] = (uint8_t)(data_type & 0xFF);
  out_frame[i++] = (uint8_t)(data_type >> 8);
  out_frame[i++] = (uint8_t)data_len;

  int copy_len = (int)data_len;
  if (copy_len > 0) {
    memcpy(&out_frame[i], data, copy_len);
    i += copy_len;
  }
  addToOfflineQueue(out_frame, i);

  if (_serial->isConnected()) {
    uint8_t frame[1];
    frame[0] = PUSH_CODE_MSG_WAITING; // send push 'tickle'
    _serial->writeFrame(frame, 1);
  }
  if (_listener) {
    _listener->onChannelDataRecv(pkt, channel, data_type, data, data_len);
  }
}

uint8_t MyMesh::onContactRequest(const ContactInfo &contact, uint32_t sender_timestamp, const uint8_t *data,
                                 uint8_t len, uint8_t *reply) {
  if (data[0] == REQ_TYPE_GET_TELEMETRY_DATA) {
    uint8_t permissions = 0;
    uint8_t cp = contact.flags >> 1; // LSB used as 'favourite' bit (so only use upper bits)

    if (_prefs.telemetry_mode_base == TELEM_MODE_ALLOW_ALL) {
      permissions = TELEM_PERM_BASE;
    } else if (_prefs.telemetry_mode_base == TELEM_MODE_ALLOW_FLAGS) {
      permissions = cp & TELEM_PERM_BASE;
    }

    if (_prefs.telemetry_mode_loc == TELEM_MODE_ALLOW_ALL) {
      permissions |= TELEM_PERM_LOCATION;
    } else if (_prefs.telemetry_mode_loc == TELEM_MODE_ALLOW_FLAGS) {
      permissions |= cp & TELEM_PERM_LOCATION;
    }

    if (_prefs.telemetry_mode_env == TELEM_MODE_ALLOW_ALL) {
      permissions |= TELEM_PERM_ENVIRONMENT;
    } else if (_prefs.telemetry_mode_env == TELEM_MODE_ALLOW_FLAGS) {
      permissions |= cp & TELEM_PERM_ENVIRONMENT;
    }

    uint8_t perm_mask = ~(data[1]);    // NEW: first reserved byte (of 4), is now inverse mask to apply to permissions
    permissions &= perm_mask;

    if (permissions & TELEM_PERM_BASE) { // only respond if base permission bit is set
      telemetry.reset();
      telemetry.addVoltage(TELEM_CHANNEL_SELF, (float)board.getBattMilliVolts() / 1000.0f);
      // query other sensors -- target specific
      // lou: when the owner lets everyone ask for the position, everyone gets the rounded one; a
      // contact allowed by name gets it exact (helpers/PositionRounding.h)
      double exact_lat = sensors.node_lat, exact_lon = sensors.node_lon;
      if (telemetryPositionRounded(_prefs.lou_pos_round, _prefs.telemetry_mode_loc == TELEM_MODE_ALLOW_ALL)) {
        roundPosition(_prefs.lou_pos_round, &sensors.node_lat, &sensors.node_lon);
      }
      sensors.querySensors(permissions, telemetry);
      sensors.node_lat = exact_lat;
      sensors.node_lon = exact_lon;

      float temperature = board.getMCUTemperature();
      if(!isnan(temperature)) { // Supported boards with built-in temperature sensor. ESP32-C3 may return NAN
        telemetry.addTemperature(TELEM_CHANNEL_SELF, temperature); // Built-in MCU Temperature
      }

      memcpy(reply, &sender_timestamp,
             4); // reflect sender_timestamp back in response packet (kind of like a 'tag')

      uint8_t tlen = telemetry.getSize();
      memcpy(&reply[4], telemetry.getBuffer(), tlen);
      return 4 + tlen;
    }
  } else if (_listener) {
    return _listener->onUnhandledRequest(contact, sender_timestamp, data, len, reply);
  }
  return 0; // unknown
}

void MyMesh::onContactResponse(const ContactInfo &contact, const uint8_t *data, uint8_t len) {
  uint32_t tag;
  memcpy(&tag, data, 4);

  if (pending_login && memcmp(&pending_login, contact.id.pub_key, 4) == 0) { // check for login response
    // yes, is response to pending sendLogin()
    pending_login = 0;

    int i = 0;
    if (memcmp(&data[4], "OK", 2) == 0) { // legacy Repeater login OK response
      out_frame[i++] = PUSH_CODE_LOGIN_SUCCESS;
      out_frame[i++] = 0; // legacy: is_admin = false
      memcpy(&out_frame[i], contact.id.pub_key, 6);
      i += 6;                                     // pub_key_prefix
    } else if (data[4] == RESP_SERVER_LOGIN_OK) { // new login response
      uint16_t keep_alive_secs = ((uint16_t)data[5]) * 16;
      if (keep_alive_secs > 0) {
        startConnection(contact, keep_alive_secs);
      }
      out_frame[i++] = PUSH_CODE_LOGIN_SUCCESS;
      out_frame[i++] = data[6]; // permissions (eg. is_admin)
      memcpy(&out_frame[i], contact.id.pub_key, 6);
      i += 6; // pub_key_prefix
      memcpy(&out_frame[i], &tag, 4);
      i += 4; // NEW: include server timestamp
      out_frame[i++] = data[7]; // NEW (v7): ACL permissions
      out_frame[i++] = data[12]; // FIRMWARE_VER_LEVEL
    } else {
      out_frame[i++] = PUSH_CODE_LOGIN_FAIL;
      out_frame[i++] = 0; // reserved
      memcpy(&out_frame[i], contact.id.pub_key, 6);
      i += 6; // pub_key_prefix
    }
    _serial->writeFrame(out_frame, i);
  } else if (len > 4 && // check for status response
             pending_status &&
             memcmp(&pending_status, contact.id.pub_key, 4) == 0 // legacy matching scheme
                                                                 // FUTURE: tag == pending_status
  ) {
    pending_status = 0;

    int i = 0;
    out_frame[i++] = PUSH_CODE_STATUS_RESPONSE;
    out_frame[i++] = 0; // reserved
    memcpy(&out_frame[i], contact.id.pub_key, 6);
    i += 6; // pub_key_prefix
    memcpy(&out_frame[i], &data[4], len - 4);
    i += (len - 4);
    _serial->writeFrame(out_frame, i);
  } else if (len > 4 && tag == pending_telemetry) {  // check for matching response tag
    pending_telemetry = 0;

    int i = 0;
    out_frame[i++] = PUSH_CODE_TELEMETRY_RESPONSE;
    out_frame[i++] = 0; // reserved
    memcpy(&out_frame[i], contact.id.pub_key, 6);
    i += 6; // pub_key_prefix
    memcpy(&out_frame[i], &data[4], len - 4);
    i += (len - 4);
    _serial->writeFrame(out_frame, i);
  } else if (len > 4 && tag == pending_req) {  // check for matching response tag
    pending_req = 0;

    int i = 0;
    out_frame[i++] = PUSH_CODE_BINARY_RESPONSE;
    out_frame[i++] = 0; // reserved
    memcpy(&out_frame[i], &tag, 4);   // app needs to match this to RESP_CODE_SENT.tag
    i += 4;
    memcpy(&out_frame[i], &data[4], len - 4);
    i += (len - 4);
    _serial->writeFrame(out_frame, i);
  } else {
    bool handled;
    if (_listener && len > 4) {
      handled = _listener->onUnhandledResponse(contact, tag, &data[4], len - 4);
    } else {
      handled = false;
    }
    if (!handled) {   // let the app know about unknown/unhandled responses (eg. push telemetry packets)
      int i = 0;
      out_frame[i++] = PUSH_CODE_BINARY_RESPONSE;
      out_frame[i++] = 0; // reserved
      memcpy(&out_frame[i], data, len);
      i += len;
      _serial->writeFrame(out_frame, i);
    }
  }
}

bool MyMesh::onContactPathRecv(ContactInfo& contact, uint8_t* in_path, uint8_t in_path_len, uint8_t* out_path, uint8_t out_path_len, uint8_t extra_type, uint8_t* extra, uint8_t extra_len) {
  if (extra_type == PAYLOAD_TYPE_RESPONSE && extra_len > 4) {
    uint32_t tag;
    memcpy(&tag, extra, 4);

    if (tag == pending_discovery) {  // check for matching response tag)
      pending_discovery = 0;

      if (!mesh::Packet::isValidPathLen(in_path_len) || !mesh::Packet::isValidPathLen(out_path_len)) {
        MESH_DEBUG_PRINTLN("onContactPathRecv, invalid path sizes: %d, %d", in_path_len, out_path_len);
      } else {
        int i = 0;
        out_frame[i++] = PUSH_CODE_PATH_DISCOVERY_RESPONSE;
        out_frame[i++] = 0; // reserved
        memcpy(&out_frame[i], contact.id.pub_key, 6);
        i += 6; // pub_key_prefix
        out_frame[i++] = out_path_len;
        i += mesh::Packet::writePath(&out_frame[i], out_path, out_path_len);
        out_frame[i++] = in_path_len;
        i += mesh::Packet::writePath(&out_frame[i], in_path, in_path_len);
        // NOTE: telemetry data in 'extra' is discarded at present

        _serial->writeFrame(out_frame, i);
      }
      return false;  // DON'T send reciprocal path!
    }
  }
  // let base class handle received path and data
  return BaseChatMesh::onContactPathRecv(contact, in_path, in_path_len, out_path, out_path_len, extra_type, extra, extra_len);
}

void MyMesh::onControlDataRecv(mesh::Packet *packet) {
  uint8_t type = packet->payload_len > 0 ? packet->payload[0] & 0xF0 : 0;
  if (type == AUTOSCOPE_CTL_REQ || type == AUTOSCOPE_CTL_RESP) {   // read here, and passed to the app as stock does
    AutoScopeReply as_reply;   // every reply and beacon heard, whoever asked
    if (AutoScope::parseReply(packet->payload, packet->payload_len, as_reply)) {
      autoscope_last_heard = monoSecs();
      autoscope_heard.put(as_reply, packet->_snr, autoscope_last_heard);
      adoptAutoScope();
    }
  }

  if (packet->payload_len + 4 > sizeof(out_frame)) {
    MESH_DEBUG_PRINTLN("onControlDataRecv(), payload_len too long: %d", packet->payload_len);
    return;
  }
  int i = 0;
  out_frame[i++] = PUSH_CODE_CONTROL_DATA;
  out_frame[i++] = (int8_t)(_radio->getLastSNR() * 4);
  out_frame[i++] = (int8_t)(_radio->getLastRSSI());
  out_frame[i++] = packet->path_len;
  memcpy(&out_frame[i], packet->payload, packet->payload_len);
  i += packet->payload_len;

  if (_serial->isConnected()) {
    _serial->writeFrame(out_frame, i);
  } else {
    MESH_DEBUG_PRINTLN("onControlDataRecv(), data received while app offline");
  }

  if (_listener) _listener->onControlDataRecv(packet);
}

void MyMesh::sendAutoScopeReq() {
  uint8_t data[AUTOSCOPE_REQ_LEN];
  uint32_t tag;
  getRNG()->random((uint8_t *) &tag, 4);
  int len = AutoScope::buildRequest(tag, data, sizeof(data));
  auto pkt = len > 0 ? createControlData(data, len) : NULL;
  if (pkt) {
    sendZeroHop(pkt);
    autoscope_asked_at = _ms->getMillis();
  }
}

uint32_t MyMesh::monoSecs() const {
  return _ms->getMillis() / 1000;
}

// a relayed packet tells that repeaters are in earshot; a relay of our own tagged send clears the miss watch
void MyMesh::logRx(mesh::Packet* packet, int len, float score) {
  if (!packet->isRouteFlood() || packet->getPathHashCount() == 0) return;
  autoscope_last_relay = monoSecs();
  if (autoscope_pending_until) {
    uint8_t hash[MAX_HASH_SIZE];
    packet->calculatePacketHash(hash);
    if (memcmp(hash, autoscope_pending_hash, MAX_HASH_SIZE) == 0) {
      autoscope_pending_until = 0;
      autoscope_misses = 0;
    }
  }
}

// the learned region goes: sends are untagged again, learning goes on (silence or misses)
void MyMesh::dropAutoScope() {
  memset(_prefs.default_scope_name, 0, sizeof(_prefs.default_scope_name));
  memset(_prefs.default_scope_key, 0, sizeof(_prefs.default_scope_key));
  autoscope_save_due = regionSaveDueOnChange(_prefs.lou_region_save);
}

void MyMesh::adoptAutoScope() {
  uint16_t current_fp = _prefs.default_scope_name[0] ? AutoScope::fingerprint(_prefs.default_scope_key) : 0;
  uint32_t now = monoSecs();
  const AutoScopeHeard* e = AutoScope::toAdopt(autoScopeLearning(), autoscope_heard, current_fp, now,
                                               now < autoscope_blocked_until ? autoscope_blocked_fp : 0);
  if (e == NULL) return;
  char hashed[AUTOSCOPE_MAX_NAME + 2];
  snprintf(hashed, sizeof(hashed), "#%s", e->name);
  TransportKeyStore temp;
  TransportKey key;
  temp.getAutoKeyFor(0, hashed, key);
  if (AutoScope::fingerprint(key.key) != e->fp) return;   // a reply whose name and fingerprint disagree
  strcpy(_prefs.default_scope_name, e->name);
  memcpy(_prefs.default_scope_key, key.key, sizeof(key.key));
  _prefs.default_scope_auto = AUTOSCOPE_DEFS_LEARNED;   // an untouched companion's first region is learned, not pinned
  autoscope_save_due = regionSaveDueOnChange(_prefs.lou_region_save);   // in RAM at once, to flash at most every AUTOSCOPE_SAVE_MILLIS
}

// the one request after boot; the silence and miss drops; the lazy save of a learned change
void MyMesh::autoScopeLoop() {
  bool learning = autoScopeLearning();
  if (autoscope_ask_at && millisHasNowPassed(autoscope_ask_at)) {
    autoscope_ask_at = 0;
    if (learning) sendAutoScopeReq();
  }
  uint32_t now = monoSecs();
  if (autoscope_pending_until && millisHasNowPassed(autoscope_pending_until)) {
    autoscope_pending_until = 0;
    if (autoscope_misses < 255) autoscope_misses++;
  }
  if (learning && _prefs.default_scope_name[0]) {
    if (AutoScope::missDrop(autoscope_misses, now, autoscope_last_relay)) {
      autoscope_blocked_fp = AutoScope::fingerprint(_prefs.default_scope_key);
      autoscope_blocked_until = now + AUTOSCOPE_BLOCK_SECS;
      autoscope_misses = 0;
      dropAutoScope();
    } else if (AutoScope::silent(now, autoscope_last_heard)) {
      dropAutoScope();
    }
  }
  if (autoscope_save_due && (autoscope_saved_at == 0 || millisHasNowPassed(autoscope_saved_at + AUTOSCOPE_SAVE_MILLIS))) {
    savePrefs();
    autoscope_save_due = false;
    autoscope_saved_at = _ms->getMillis();
  }
}

void MyMesh::onRawDataRecv(mesh::Packet *packet) {
  if (packet->payload_len + 4 > sizeof(out_frame)) {
    MESH_DEBUG_PRINTLN("onRawDataRecv(), payload_len too long: %d", packet->payload_len);
    return;
  }
  int i = 0;
  out_frame[i++] = PUSH_CODE_RAW_DATA;
  out_frame[i++] = (int8_t)(_radio->getLastSNR() * 4);
  out_frame[i++] = (int8_t)(_radio->getLastRSSI());
  out_frame[i++] = 0xFF; // reserved (possibly path_len in future)
  memcpy(&out_frame[i], packet->payload, packet->payload_len);
  i += packet->payload_len;

  if (_serial->isConnected()) {
    _serial->writeFrame(out_frame, i);
  } else {
    MESH_DEBUG_PRINTLN("onRawDataRecv(), data received while app offline");
  }
  if (_listener) {
    _listener->onRawDataRecv(packet);
  }
}

void MyMesh::onTraceRecv(mesh::Packet *packet, uint32_t tag, uint32_t auth_code, uint8_t flags,
                         const uint8_t *path_snrs, const uint8_t *path_hashes, uint8_t path_len) {
  uint8_t path_sz = flags & 0x03;  // NEW v1.11+
  if (12 + path_len + (path_len >> path_sz) + 1 > sizeof(out_frame)) {
    MESH_DEBUG_PRINTLN("onTraceRecv(), path_len is too long: %d", (uint32_t)path_len);
    return;
  }
  int i = 0;
  out_frame[i++] = PUSH_CODE_TRACE_DATA;
  out_frame[i++] = 0; // reserved
  out_frame[i++] = path_len;
  out_frame[i++] = flags;
  memcpy(&out_frame[i], &tag, 4);
  i += 4;
  memcpy(&out_frame[i], &auth_code, 4);
  i += 4;
  memcpy(&out_frame[i], path_hashes, path_len);
  i += path_len;

  memcpy(&out_frame[i], path_snrs, path_len >> path_sz);
  i += path_len >> path_sz;
  out_frame[i++] = (int8_t)(packet->getSNR() * 4); // extra/final SNR (to this node)

  if (_serial->isConnected()) {
    _serial->writeFrame(out_frame, i);
  } else {
    MESH_DEBUG_PRINTLN("onTraceRecv(), data received while app offline");
  }
  if (_listener) {
    _listener->onTraceRecv(packet, tag, auth_code, flags, path_snrs, path_hashes, path_len);
  }
}

uint32_t MyMesh::calcFloodTimeoutMillisFor(uint32_t pkt_airtime_millis) const {
  return SEND_TIMEOUT_BASE_MILLIS + (FLOOD_SEND_TIMEOUT_FACTOR * pkt_airtime_millis);
}
uint32_t MyMesh::calcDirectTimeoutMillisFor(uint32_t pkt_airtime_millis, uint8_t path_len) const {
  uint8_t path_hash_count = path_len & 63;
  return SEND_TIMEOUT_BASE_MILLIS +
         ((pkt_airtime_millis * DIRECT_SEND_PERHOP_FACTOR + DIRECT_SEND_PERHOP_EXTRA_MILLIS) *
          (path_hash_count + 1));
}

void MyMesh::onSendTimeout() {}

MyMesh::MyMesh(mesh::Radio &radio, mesh::RNG &rng, mesh::RTCClock &rtc, SimpleMeshTables &tables, DataStore& store)
    : BaseChatMesh(radio, *new ArduinoMillis(), rng, rtc, *new StaticPoolPacketManager(16), tables),
      _serial(NULL), telemetry(MAX_PACKET_PAYLOAD - 4), _store(&store), _listener(NULL), _iter(0) {
  _iter_started = false;
  _cli_rescue = false;
  cli_command[0] = 0;
  offline_queue_len = 0;
  app_target_ver = 0;
  clearPendingReqs();
  next_ack_idx = 0;
  sign_data = NULL;
  dirty_contacts_expiry = 0;
  autoscope_ask_at = futureMillis(AUTOSCOPE_FIRST_ASK_MILLIS);
  autoscope_asked_at = autoscope_saved_at = autoscope_pending_until = 0;
  autoscope_last_heard = autoscope_last_relay = autoscope_blocked_until = 0;
  autoscope_misses = 0;
  autoscope_blocked_fp = 0;
  autoscope_save_due = false;
  memset(advert_paths, 0, sizeof(advert_paths));
  memset(send_scope.key, 0, sizeof(send_scope.key));
  send_unscoped = false;

  // defaults
  _prefs.airtime_factor = 1.0;
  _prefs.tx_delay_factor = 0.5f;
  _prefs.direct_tx_delay_factor = 0.2f;
  strcpy(_prefs.node_name, "NONAME");
  _prefs.freq = LORA_FREQ;
  _prefs.sf = LORA_SF;
  _prefs.bw = LORA_BW;
  _prefs.cr = LORA_CR;
  _prefs.tx_power_dbm = LORA_TX_POWER;
  _prefs.gps_enabled = 0;       // GPS disabled by default
  _prefs.gps_interval = 0;      // No automatic GPS updates by default
  _prefs.radio_fem_rxgain = 1;
#ifdef RADIO_FEM_TXGAIN
  _prefs.radio_fem_txgain = RADIO_FEM_TXGAIN;   // board-specific default for PA
#else
  _prefs.radio_fem_txgain = 0;
#endif
  //_prefs.rx_delay_base = 10.0f;  enable once new algo fixed
  _prefs.setRepeatEn(false);
#if defined(USE_SX1262) || defined(USE_SX1268)
#ifdef SX126X_RX_BOOSTED_GAIN
  _prefs.rx_boosted_gain = SX126X_RX_BOOSTED_GAIN;
#else
  _prefs.rx_boosted_gain = 1; // enabled by default
#endif
#endif
}

// lou: bench-only start timing inside begin (backlog L22-X21, X34), never in a release.
#ifdef LOU_BOOT_TIMES
  #define LOU_BEGIN_MARK(step) Serial.printf("begin %lu ms %s\n", (unsigned long) millis(), step)
#else
  #define LOU_BEGIN_MARK(step)
#endif

void MyMesh::begin() {
  LOU_BEGIN_MARK("start");
  BaseChatMesh::begin();
  LOU_BEGIN_MARK("base");

  if (!loadIdentityFromTwoCopies()) {
    self_id = radio_new_identity(); // create new random identity
    int count = 0;
    while (count < 10 && (self_id.pub_key[0] == 0x00 || self_id.pub_key[0] == 0xFF)) { // reserved id hashes
      self_id = radio_new_identity();
      count++;
    }
    _store->saveMainIdentity(self_id);
    _store->saveBackupIdentity(self_id);   // lou
  }

// if name is provided as a build flag, use that as default node name instead
  LOU_BEGIN_MARK("identity");
#ifdef ADVERT_NAME
  strcpy(_prefs.node_name, ADVERT_NAME);
#else
  // use hex of first 4 bytes of identity public key as default node name
  char pub_key_hex[10];
  mesh::Utils::toHex(pub_key_hex, self_id.pub_key, 4);
  strcpy(_prefs.node_name, pub_key_hex);
#endif

  // if build provides default-scope, init with that
#ifdef DEFAULT_FLOOD_SCOPE_NAME
  strcpy(_prefs.default_scope_name, DEFAULT_FLOOD_SCOPE_NAME);
  {
    TransportKeyStore temp;
    TransportKey key;
    temp.getAutoKeyFor(0, "#" DEFAULT_FLOOD_SCOPE_NAME, key);
    memcpy(_prefs.default_scope_key, key.key, sizeof(key.key));
  }
#endif

  // load persisted prefs
  _store->loadPrefs(_prefs);
  LOU_BEGIN_MARK("prefs");
  keepPrefsInTwoCopies();
  LOU_BEGIN_MARK("prefs copies");
  autoscope_save_due = regionSaveDueAtStart(_prefs.lou_region_save, _prefs.default_scope_auto, _prefs.default_scope_name[0] != 0);
  sensors.node_lat = _prefs.node_lat;
  sensors.node_lon = _prefs.node_lon;

  // sanitise bad pref values
  _prefs.rx_delay_base = constrain(_prefs.rx_delay_base, 0, 20.0f);
  _prefs.tx_delay_factor = constrain(_prefs.tx_delay_factor, 0, 2.0f);
  _prefs.direct_tx_delay_factor = constrain(_prefs.direct_tx_delay_factor, 0, 2.0f);
  _prefs.airtime_factor = constrain(_prefs.airtime_factor, 0, 9.0f);
  _prefs.freq = constrain(_prefs.freq, 150.0f, 2500.0f);
  _prefs.bw = constrain(_prefs.bw, 7.8f, 500.0f);
  _prefs.sf = constrain(_prefs.sf, 5, 12);
  _prefs.cr = constrain(_prefs.cr, 5, 8);
  _prefs.tx_power_dbm = constrain(_prefs.tx_power_dbm, -9, MAX_LORA_TX_POWER);
  _prefs.gps_enabled = constrain(_prefs.gps_enabled, 0, 1);  // Ensure boolean 0 or 1
  _prefs.gps_interval = constrain(_prefs.gps_interval, 0, 86400);  // Max 24 hours
  _prefs.adc_multiplier = constrain(_prefs.adc_multiplier, 0.0f, 10.0f);
  if (!board.setAdcMultiplier(_prefs.adc_multiplier)) _prefs.adc_multiplier = 0.0f;

  _active_ble_pin = _prefs.ble_pin;

  resetContacts();
  _store->loadContacts(this);
  LOU_BEGIN_MARK("contacts");
  bootstrapRTCfromContacts();
  addChannel("Public", PUBLIC_GROUP_PSK); // pre-configure public channel
  _store->loadChannels(this);
  LOU_BEGIN_MARK("channels");
  loadWaitingMessages();
  LOU_BEGIN_MARK("waiting");
  loadBlocked();
  LOU_BEGIN_MARK("blocked");

  radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
  _power_rx_applied = 0xFF;
  radio_driver.setTxPower(_prefs.tx_power_dbm);
  radio_driver.setRxBoostedGainMode(_prefs.rx_boosted_gain);

  board.attachDynamicPrefs(_prefs.getCustom());
  LOU_BEGIN_MARK("radio params");

  MESH_DEBUG_PRINTLN("RX Boosted Gain Mode: %s",
                     radio_driver.getRxBoostedGainMode() ? "Enabled" : "Disabled");
}

const char *MyMesh::getNodeName() {
  return _prefs.node_name;
}
NodePrefs *MyMesh::getNodePrefs() {
  return &_prefs;
}
uint32_t MyMesh::getBLEPin() {
  return _active_ble_pin;
}
void MyMesh::setBLEPin(uint32_t active_pin) {
  _active_ble_pin = active_pin;
}

struct FreqRange {
  uint32_t lower_freq, upper_freq;
};

static FreqRange repeat_freq_ranges[] = {
  #ifdef ALLOWED_REPEAT_FREQ_RANGE
  ALLOWED_REPEAT_FREQ_RANGE
  #else
  { 433000, 433000 },
  { 869495, 869495 },
  { 918000, 918000 }
  #endif
};

bool MyMesh::isValidClientRepeatFreq(uint32_t f) const {
  for (int i = 0; i < sizeof(repeat_freq_ranges)/sizeof(repeat_freq_ranges[0]); i++) {
    auto r = &repeat_freq_ranges[i];
    if (f >= r->lower_freq && f <= r->upper_freq) return true;
  }
  return false;
}

void MyMesh::startInterface(BaseSerialInterface &serial) {
  _serial = &serial;
  serial.enable();
}

void MyMesh::handleCmdFrame(size_t len) {
  if (cmd_frame[0] == CMD_DEVICE_QUERY && len >= 2) { // sent when app establishes connection
    app_target_ver = cmd_frame[1];                    // which version of protocol does app understand

    int i = 0;
    out_frame[i++] = RESP_CODE_DEVICE_INFO;
    out_frame[i++] = FIRMWARE_VER_CODE;
    out_frame[i++] = MAX_CONTACTS / 2;   // v3+
    out_frame[i++] = MAX_GROUP_CHANNELS; // v3+
    memcpy(&out_frame[i], &_prefs.ble_pin, 4);
    i += 4;
    memset(&out_frame[i], 0, 12);
    strcpy((char *)&out_frame[i], FIRMWARE_BUILD_DATE);
    i += 12;
    StrHelper::strzcpy((char *)&out_frame[i], board.getManufacturerName(), 40);
    i += 40;
    StrHelper::strzcpy((char *)&out_frame[i], FIRMWARE_VERSION, 20);
    i += 20;
    out_frame[i++] = _prefs.isRepeatEn() ? 1 : 0;   // v9+
    out_frame[i++] = _prefs.path_hash_mode;  // v10+
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_APP_START && (_handover.linkLost(), true) &&
             len >= 8) { // sent when app establishes connection, respond with node ID
    //  cmd_frame[1..7]  reserved future
    char *app_name = (char *)&cmd_frame[8];
    cmd_frame[len] = 0; // make app_name null terminated
    MESH_DEBUG_PRINTLN("App %s connected", app_name);

    _iter_started = false; // stop any left-over ContactsIterator
    int i = 0;
    out_frame[i++] = RESP_CODE_SELF_INFO;
    out_frame[i++] = ADV_TYPE_CHAT; // what this node Advert identifies as (maybe node's pronouns too?? :-)
    out_frame[i++] = _prefs.tx_power_dbm;
    out_frame[i++] = MAX_LORA_TX_POWER;
    memcpy(&out_frame[i], self_id.pub_key, PUB_KEY_SIZE);
    i += PUB_KEY_SIZE;

    int32_t lat, lon;
    lat = (sensors.node_lat * 1000000.0);
    lon = (sensors.node_lon * 1000000.0);
    memcpy(&out_frame[i], &lat, 4);
    i += 4;
    memcpy(&out_frame[i], &lon, 4);
    i += 4;
    out_frame[i++] = _prefs.multi_acks; // new v7+
    out_frame[i++] = _prefs.advert_loc_policy;
    out_frame[i++] = (_prefs.telemetry_mode_env << 4) | (_prefs.telemetry_mode_loc << 2) |
                     (_prefs.telemetry_mode_base); // v5+
    out_frame[i++] = _prefs.manual_add_contacts;

    uint32_t freq = _prefs.freq * 1000;
    memcpy(&out_frame[i], &freq, 4);
    i += 4;
    uint32_t bw = _prefs.bw * 1000;
    memcpy(&out_frame[i], &bw, 4);
    i += 4;
    out_frame[i++] = _prefs.sf;
    out_frame[i++] = _prefs.cr;

    int tlen = strlen(_prefs.node_name); // revisit: UTF_8 ??
    memcpy(&out_frame[i], _prefs.node_name, tlen);
    i += tlen;
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_RUN_CLI_COMMAND && len >= 3) { // V14+
    int i = 1;
    char *text = (char *)&cmd_frame[i];
    int tlen = len - i;
    text[tlen] = 0; // ensure null

    reply_buf[0] = 0;
    if (!handleCommand(text, 0, reply_buf)) {
      strcat(reply_buf, "Unknown command");   // reply_buf may have cmd prefix from 'text'
    }
    out_frame[0] = RESP_CODE_CLI_REPLY;
    int rlen = strlen(reply_buf);
    memcpy(&out_frame[1], reply_buf, rlen);
    _serial->writeFrame(out_frame, 1 + rlen);
  } else if (cmd_frame[0] == CMD_SEND_TXT_MSG && len >= 14) {
    int i = 1;
    uint8_t txt_type = cmd_frame[i++];
    uint8_t attempt = cmd_frame[i++];
    uint32_t msg_timestamp;
    memcpy(&msg_timestamp, &cmd_frame[i], 4);
    i += 4;
    uint8_t *pub_key_prefix = &cmd_frame[i];
    i += 6;
    ContactInfo *recipient = lookupContactByPubKey(pub_key_prefix, 6);
    if (recipient && (txt_type == TXT_TYPE_PLAIN || txt_type == TXT_TYPE_CLI_DATA || txt_type == TXT_TYPE_CLI_COMMAND)) {
      char *text = (char *)&cmd_frame[i];
      int tlen = len - i;
      uint32_t est_timeout;
      text[tlen] = 0; // ensure null
      int result;
      uint32_t expected_ack;
      if (txt_type == TXT_TYPE_CLI_DATA || txt_type == TXT_TYPE_CLI_COMMAND) {
        msg_timestamp = getRTCClock()->getCurrentTimeUnique(); // Use node's RTC instead of app timestamp to avoid tripping replay protection
        result = sendCommandData(*recipient, msg_timestamp, attempt, txt_type, text, est_timeout);
        expected_ack = 0; // no Ack expected
      } else {
        result = sendMessage(*recipient, msg_timestamp, attempt, text, expected_ack, est_timeout);
      }
      // TODO: add expected ACK to table
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        if (expected_ack) {
          expected_ack_table[next_ack_idx].msg_sent = _ms->getMillis(); // add to circular table
          expected_ack_table[next_ack_idx].ack = expected_ack;
          expected_ack_table[next_ack_idx].contact = recipient;
          next_ack_idx = (next_ack_idx + 1) % EXPECTED_ACK_TABLE_SIZE;
        }

        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &expected_ack, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
        // lou: with `resend` set, the radio tries a first attempt again by itself
        if (txt_type == TXT_TYPE_PLAIN && _prefs.lou_resend > 0 && attempt == 0 && expected_ack != 0 &&
            !_resends.take(_prefs.lou_resend, attempt, pub_key_prefix, msg_timestamp, text, expected_ack, millis(), est_timeout)) {
          tellResend(RESEND_TOLD_NOT_TAKEN, expected_ack, 0, 0);
        }
      }
    } else {
      writeErrFrame(recipient == NULL
                        ? ERR_CODE_NOT_FOUND
                        : ERR_CODE_UNSUPPORTED_CMD); // unknown recipient, or unsupported TXT_TYPE_*
    }
  } else if (cmd_frame[0] == CMD_SEND_CHANNEL_TXT_MSG && len >= 7) { // send GroupChannel text msg
    // 7 = code, txt_type, channel_idx and the 4 byte timestamp; the text may be empty.
    // Without this the text length below is computed as len - 7 and turns negative.
    int i = 1;
    uint8_t txt_type = cmd_frame[i++]; // should be TXT_TYPE_PLAIN
    uint8_t channel_idx = cmd_frame[i++];
    uint32_t msg_timestamp;
    memcpy(&msg_timestamp, &cmd_frame[i], 4);
    i += 4;
    const char *text = (char *)&cmd_frame[i];

    if (txt_type != TXT_TYPE_PLAIN) {
      writeErrFrame(ERR_CODE_UNSUPPORTED_CMD);
    } else {
      ChannelDetails channel;
      bool success = getChannel(channel_idx, channel);
      if (success && sendGroupMessage(msg_timestamp, channel.channel, _prefs.node_name, text, len - i)) {
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_NOT_FOUND); // bad channel_idx
      }
    }
  } else if (cmd_frame[0] == CMD_SEND_CHANNEL_DATA) { // send GroupChannel datagram
    if (len < 4) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      return;
    }
    int i = 1;
    uint8_t channel_idx = cmd_frame[i++];
    uint8_t path_len = cmd_frame[i++];

    // validate path len, allowing 0xFF for flood
    if (!mesh::Packet::isValidPathLen(path_len) && path_len != OUT_PATH_UNKNOWN) {
      MESH_DEBUG_PRINTLN("CMD_SEND_CHANNEL_DATA invalid path size: %d", path_len);
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      return;
    }

    // parse provided path if not flood
    uint8_t path[MAX_PATH_SIZE];
    if (path_len != OUT_PATH_UNKNOWN) {
      i += mesh::Packet::writePath(path, &cmd_frame[i], path_len);
    }

    uint16_t data_type = ((uint16_t)cmd_frame[i]) | (((uint16_t)cmd_frame[i + 1]) << 8);
    i += 2;
    const uint8_t *payload = &cmd_frame[i];
    int payload_len = (len > (size_t)i) ? (int)(len - i) : 0;

    ChannelDetails channel;
    if (!getChannel(channel_idx, channel)) {
      writeErrFrame(ERR_CODE_NOT_FOUND); // bad channel_idx
    } else if (data_type == DATA_TYPE_RESERVED) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else if (payload_len > MAX_GROUP_DATA_LENGTH) {
      MESH_DEBUG_PRINTLN("CMD_SEND_CHANNEL_DATA payload too long: %d > %d", payload_len, MAX_GROUP_DATA_LENGTH);
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else if (sendGroupData(channel.channel, path, path_len, data_type, payload, payload_len)) {
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL);
    }
  } else if (cmd_frame[0] == CMD_GET_CONTACTS) { // get Contact list
    if (_iter_started) {
      writeErrFrame(ERR_CODE_BAD_STATE); // iterator is currently busy
    } else {
      if (len >= 5) { // has optional 'since' param
        memcpy(&_iter_filter_since, &cmd_frame[1], 4);
      } else {
        _iter_filter_since = 0;
      }

      uint8_t reply[5];
      reply[0] = RESP_CODE_CONTACTS_START;
      uint32_t count = getNumContacts(); // total, NOT filtered count
      memcpy(&reply[1], &count, 4);
      _serial->writeFrame(reply, 5);

      // start iterator
      _iter = startContactsIterator();
      _iter_started = true;
      _most_recent_lastmod = 0;
    }
  } else if (cmd_frame[0] == CMD_SET_ADVERT_NAME && len >= 2) {
    int nlen = len - 1;
    if (nlen > sizeof(_prefs.node_name) - 1) nlen = sizeof(_prefs.node_name) - 1; // max len
    memcpy(_prefs.node_name, &cmd_frame[1], nlen);
    _prefs.node_name[nlen] = 0; // null terminator
    savePrefs();
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_SET_ADVERT_LATLON && len >= 9) {
    int32_t lat, lon, alt = 0;
    memcpy(&lat, &cmd_frame[1], 4);
    memcpy(&lon, &cmd_frame[5], 4);
    if (len >= 13) {
      memcpy(&alt, &cmd_frame[9], 4); // for FUTURE support
    }
    if (lat <= 90 * 1E6 && lat >= -90 * 1E6 && lon <= 180 * 1E6 && lon >= -180 * 1E6) {
      sensors.node_lat = ((double)lat) / 1000000.0;
      sensors.node_lon = ((double)lon) / 1000000.0;
      savePrefs();
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG); // invalid geo coordinate
    }
  } else if (cmd_frame[0] == CMD_GET_DEVICE_TIME) {
    uint8_t reply[5];
    reply[0] = RESP_CODE_CURR_TIME;
    uint32_t now = getRTCClock()->getCurrentTime();
    memcpy(&reply[1], &now, 4);
    _serial->writeFrame(reply, 5);
  } else if (cmd_frame[0] == CMD_SET_DEVICE_TIME && len >= 5) {
    uint32_t secs;
    memcpy(&secs, &cmd_frame[1], 4);
    uint32_t curr = getRTCClock()->getCurrentTime();
    // lou: a clock that cannot be the present may be set back by the app; stock takes only a
    // later time, which leaves a radio whose clock ran ahead out of reach of its own app.
    if (secs >= curr || !rtcTimePlausible(curr, rtcBuildDayEpoch(__DATE__))) {
      getRTCClock()->setCurrentTime(secs);
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_SEND_SELF_ADVERT) {
    mesh::Packet* pkt;
    if (_prefs.advert_loc_policy == ADVERT_LOC_NONE) {
      pkt = createSelfAdvert(_prefs.node_name);
    } else {
      pkt = createSelfAdvert(_prefs.node_name, sensors.node_lat, sensors.node_lon);
    }
    if (pkt) {
      if (len >= 2 && cmd_frame[1] == 1) { // optional param (1 = flood, 0 = zero hop)
        unsigned long delay_millis = 0;
        TransportKey default_scope;
        memcpy(&default_scope.key, _prefs.default_scope_key, sizeof(default_scope.key));
        sendFloodScoped(default_scope, pkt, delay_millis);
      } else {
        sendZeroHop(pkt);
      }
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL);
    }
  } else if (cmd_frame[0] == CMD_RESET_PATH && len >= 1 + 32) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      recipient->out_path_len = OUT_PATH_UNKNOWN;
      // recipient->lastmod = ??   shouldn't be needed, app already has this version of contact
      dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // unknown contact
    }
  } else if (cmd_frame[0] == CMD_ADD_UPDATE_CONTACT && len >= 1 + 32 + 2 + 1) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    uint32_t last_mod = getRTCClock()->getCurrentTime();  // fallback value if not present in cmd_frame
    if (recipient) {
      updateContactFromFrame(*recipient, last_mod, cmd_frame, len);
      recipient->lastmod = last_mod;
      dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
      writeOKFrame();
    } else {
      ContactInfo contact;
      updateContactFromFrame(contact, last_mod, cmd_frame, len);
      contact.lastmod = last_mod;
      contact.sync_since = 0;
      if (addContact(contact)) {
        dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      }
    }
  } else if (cmd_frame[0] == CMD_REMOVE_CONTACT) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient && removeContact(*recipient)) {
      _store->deleteBlobByKey(pub_key, PUB_KEY_SIZE);
      dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // not found, or unable to remove
    }
  } else if (cmd_frame[0] == CMD_SHARE_CONTACT) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      if (shareContactZeroHop(*recipient)) {
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_TABLE_FULL); // unable to send
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND);
    }
  } else if (cmd_frame[0] == CMD_GET_CONTACT_BY_KEY) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *contact = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (contact) {
      writeContactRespFrame(RESP_CODE_CONTACT, *contact);
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // not found
    }
  } else if (cmd_frame[0] == CMD_EXPORT_CONTACT) {
    if (len < 1 + PUB_KEY_SIZE) {
      // export SELF
      mesh::Packet* pkt;
      if (_prefs.advert_loc_policy == ADVERT_LOC_NONE) {
        pkt = createSelfAdvert(_prefs.node_name);
      } else {
        pkt = createSelfAdvert(_prefs.node_name, sensors.node_lat, sensors.node_lon);
      }
      if (pkt) {
        pkt->header |= ROUTE_TYPE_FLOOD; // would normally be sent in this mode

        out_frame[0] = RESP_CODE_EXPORT_CONTACT;
        uint8_t out_len = pkt->writeTo(&out_frame[1]);
        releasePacket(pkt); // undo the obtainNewPacket()
        _serial->writeFrame(out_frame, out_len + 1);
      } else {
        writeErrFrame(ERR_CODE_TABLE_FULL); // Error
      }
    } else {
      uint8_t *pub_key = &cmd_frame[1];
      ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
      uint8_t out_len;
      if (recipient && (out_len = exportContact(*recipient, &out_frame[1])) > 0) {
        out_frame[0] = RESP_CODE_EXPORT_CONTACT;
        _serial->writeFrame(out_frame, out_len + 1);
      } else {
        writeErrFrame(ERR_CODE_NOT_FOUND); // not found
      }
    }
  } else if (cmd_frame[0] == CMD_IMPORT_CONTACT && len > 2 + 32 + 64) {
    if (importContact(&cmd_frame[1], len - 1)) {
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_SYNC_NEXT_MESSAGE) {
    int out_len;
    // lou: asking for the next message is the app's word that the last one arrived; only then
    // does it leave the queue (helpers/WaitingMessages.h).
    if (_handover.appAsksNext()) getFromOfflineQueue(out_frame);
    if (offline_queue_len > 0) {
      out_len = offline_queue[0].len;
      memcpy(out_frame, offline_queue[0].buf, out_len);
      bool written = _serial->writeFrame(out_frame, out_len) == (size_t)out_len;
      _handover.served(written);
      if (_listener) _listener->onQueueSizeChanged(offline_queue_len - (written ? 1 : 0));
    } else {
      out_frame[0] = RESP_CODE_NO_MORE_MESSAGES;
      _serial->writeFrame(out_frame, 1);
    }
  } else if (cmd_frame[0] == CMD_SET_RADIO_PARAMS) {
    int i = 1;
    uint32_t freq;
    memcpy(&freq, &cmd_frame[i], 4);
    i += 4;
    uint32_t bw;
    memcpy(&bw, &cmd_frame[i], 4);
    i += 4;
    uint8_t sf = cmd_frame[i++];
    uint8_t cr = cmd_frame[i++];
    uint8_t repeat = 0;  // default - false
    if (len > i) {
      repeat = cmd_frame[i++];   // FIRMWARE_VER_CODE  9+
    }

    if (repeat && !isValidClientRepeatFreq(freq)) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else if (freq >= 150000 && freq <= 2500000 && sf >= 5 && sf <= 12 && cr >= 5 && cr <= 8 && bw >= 7000 &&
        bw <= 500000) {
      _prefs.sf = sf;
      _prefs.cr = cr;
      _prefs.freq = (float)freq / 1000.0;
      _prefs.bw = (float)bw / 1000.0;
      _prefs.setRepeatEn(repeat != 0);
      savePrefs();

      radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
      _power_rx_applied = 0xFF;
      MESH_DEBUG_PRINTLN("OK: CMD_SET_RADIO_PARAMS: f=%d, bw=%d, sf=%d, cr=%d", freq, bw, (uint32_t)sf,
                         (uint32_t)cr);

      writeOKFrame();
    } else {
      MESH_DEBUG_PRINTLN("Error: CMD_SET_RADIO_PARAMS: f=%d, bw=%d, sf=%d, cr=%d", freq, bw, (uint32_t)sf,
                         (uint32_t)cr);
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_SET_RADIO_TX_POWER) {
    int8_t power = (int8_t)cmd_frame[1];
    if (power < -9 || power > MAX_LORA_TX_POWER) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else {
      _prefs.tx_power_dbm = power;
      savePrefs();
      radio_driver.setTxPower(_prefs.tx_power_dbm);
      writeOKFrame();
    }
  } else if (cmd_frame[0] == CMD_SET_TUNING_PARAMS) {
    int i = 1;
    uint32_t rx, af;
    memcpy(&rx, &cmd_frame[i], 4);
    i += 4;
    memcpy(&af, &cmd_frame[i], 4);
    i += 4;
    _prefs.rx_delay_base = ((float)rx) / 1000.0f;
    _prefs.airtime_factor = ((float)af) / 1000.0f;
    savePrefs();
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_GET_TUNING_PARAMS) {
    uint32_t rx = _prefs.rx_delay_base * 1000, af = _prefs.airtime_factor * 1000;
    int i = 0;
    out_frame[i++] = RESP_CODE_TUNING_PARAMS;
    memcpy(&out_frame[i], &rx, 4); i += 4;
    memcpy(&out_frame[i], &af, 4); i += 4;
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_SET_OTHER_PARAMS) {
    _prefs.manual_add_contacts = cmd_frame[1];
    if (len >= 3) {
      _prefs.telemetry_mode_base = cmd_frame[2] & 0x03; // v5+
      _prefs.telemetry_mode_loc = (cmd_frame[2] >> 2) & 0x03;
      _prefs.telemetry_mode_env = (cmd_frame[2] >> 4) & 0x03;

      if (len >= 4) {
        _prefs.advert_loc_policy = cmd_frame[3];
        if (len >= 5) {
          _prefs.multi_acks = cmd_frame[4];
        }
      }
    }
    savePrefs();
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_SET_PATH_HASH_MODE && cmd_frame[1] == 0 && len >= 3) {
    if (cmd_frame[2] >= 3) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else {
      _prefs.path_hash_mode = cmd_frame[2];
      savePrefs();
      writeOKFrame();
    }
  } else if (cmd_frame[0] == CMD_REBOOT && memcmp(&cmd_frame[1], "reboot", 6) == 0) {
    if (dirty_contacts_expiry) { // is there are pending dirty contacts write needed?
      saveContacts();
    }
    board.reboot();
  } else if (cmd_frame[0] == CMD_GET_BATT_AND_STORAGE) {
    uint8_t reply[11];
    int i = 0;
    reply[i++] = RESP_CODE_BATT_AND_STORAGE;
    uint16_t battery_millivolts = board.getBattMilliVolts();
    uint32_t used = _store->getStorageUsedKb();
    uint32_t total = _store->getStorageTotalKb();
    memcpy(&reply[i], &battery_millivolts, 2); i += 2;
    memcpy(&reply[i], &used, 4); i += 4;
    memcpy(&reply[i], &total, 4); i += 4;
    _serial->writeFrame(reply, i);
  } else if (cmd_frame[0] == CMD_EXPORT_PRIVATE_KEY) {
#if ENABLE_PRIVATE_KEY_EXPORT
    uint8_t reply[65];
    reply[0] = RESP_CODE_PRIVATE_KEY;
    self_id.writeTo(&reply[1], 64);
    _serial->writeFrame(reply, 65);
#else
    writeDisabledFrame();
#endif
  } else if (cmd_frame[0] == CMD_IMPORT_PRIVATE_KEY && len >= 65) {
#if ENABLE_PRIVATE_KEY_IMPORT
    if (!mesh::LocalIdentity::validatePrivateKey(&cmd_frame[1])) {
        writeErrFrame(ERR_CODE_ILLEGAL_ARG); // invalid key
    } else {
        mesh::LocalIdentity identity;
        identity.readFrom(&cmd_frame[1], 64);
        if (_store->saveMainIdentity(identity)) {
          _store->saveBackupIdentity(identity);   // lou: the new key is the key in both copies
          self_id = identity;
          writeOKFrame();
          // re-load contacts, to invalidate ecdh shared_secrets
          resetContacts();
          _store->loadContacts(this);
        } else {
          writeErrFrame(ERR_CODE_FILE_IO_ERROR);
        }
    }
#else
    writeDisabledFrame();
#endif
  } else if (cmd_frame[0] == CMD_SEND_RAW_DATA && len >= 6) {
    int i = 1;
    uint8_t path_len = cmd_frame[i++];
    if (path_len >= 0 && mesh::Packet::isValidPathLen(path_len)) {
      uint8_t path[MAX_PATH_SIZE];
      i += mesh::Packet::writePath(path, &cmd_frame[i], path_len);
      if (i + 4 > len) {  // min payload 4 bytes
        writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      } else {
        auto pkt = createRawData(&cmd_frame[i], len - i);
        if (pkt) {
          sendDirect(pkt, path, path_len);
          writeOKFrame();
        } else {
          writeErrFrame(ERR_CODE_TABLE_FULL);
        }
      }
    } else {
      writeErrFrame(ERR_CODE_UNSUPPORTED_CMD); // flood, not supported (yet)
    }
  } else if (cmd_frame[0] == CMD_SEND_LOGIN && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    char *password = (char *)&cmd_frame[1 + PUB_KEY_SIZE];
    cmd_frame[len] = 0; // ensure null terminator in password
    if (recipient) {
      uint32_t est_timeout;
      int result = sendLogin(*recipient, password, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        memcpy(&pending_login, recipient->id.pub_key, 4); // match this to onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &pending_login, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_SEND_ANON_REQ && len > 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    ContactInfo anon;
    if (recipient == NULL) { // FIRMWARE_VER_CODE 13+,  allow non-contact requests
      memset(&anon, 0, sizeof(anon));
      memcpy(anon.id.pub_key, pub_key, PUB_KEY_SIZE);
      anon.out_path_len = 0;   // default to zero-hop direct
      anon.type = ADV_TYPE_NONE;  // unknown
      anon.lastmod = getRTCClock()->getCurrentTime();

      if (addContact(anon)) recipient = &anon;
    }
    uint8_t *data = &cmd_frame[1 + PUB_KEY_SIZE];
    if (recipient) {
      uint32_t tag, est_timeout;
      int result = sendAnonReq(*recipient, data, len - (1 + PUB_KEY_SIZE), tag, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        pending_req = tag; // match this to onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL); // contacts full
    }
  } else if (cmd_frame[0] == CMD_SEND_STATUS_REQ && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      uint32_t tag, est_timeout;
      int result = sendRequest(*recipient, REQ_TYPE_GET_STATUS, tag, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        // FUTURE:  pending_status = tag;  // match this in onContactResponse()
        memcpy(&pending_status, recipient->id.pub_key, 4); // legacy matching scheme
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_SEND_PATH_DISCOVERY_REQ && cmd_frame[1] == 0 && len >= 2 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[2];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      uint32_t tag, est_timeout;
      // 'Path Discovery' is just a special case of flood + Telemetry req
      uint8_t req_data[9];
      req_data[0] = REQ_TYPE_GET_TELEMETRY_DATA;
      req_data[1] = ~(TELEM_PERM_BASE);  // NEW: inverse permissions mask (ie. we only want BASE telemetry)
      memset(&req_data[2], 0, 3);  // reserved
      getRNG()->random(&req_data[5], 4);   // random blob to help make packet-hash unique
      auto save = recipient->out_path_len;    // temporarily force sendRequest() to flood
      recipient->out_path_len = OUT_PATH_UNKNOWN;
      int result = sendRequest(*recipient, req_data, sizeof(req_data), tag, est_timeout);
      recipient->out_path_len = save;
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        pending_discovery = tag; // match this in onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_SEND_TELEMETRY_REQ && len >= 4 + PUB_KEY_SIZE) {  // can deprecate, in favour of CMD_SEND_BINARY_REQ
    uint8_t *pub_key = &cmd_frame[4];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      uint32_t tag, est_timeout;
      int result = sendRequest(*recipient, REQ_TYPE_GET_TELEMETRY_DATA, tag, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        pending_telemetry = tag; // match this in onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_SEND_TELEMETRY_REQ && len == 4) {  // 'self' telemetry request
    telemetry.reset();
    telemetry.addVoltage(TELEM_CHANNEL_SELF, (float)board.getBattMilliVolts() / 1000.0f);
    float temperature = board.getMCUTemperature();
    if(!isnan(temperature)) { // Supported boards with built-in temperature sensor. ESP32-C3 may return NAN
      telemetry.addTemperature(TELEM_CHANNEL_SELF, temperature); // Built-in MCU Temperature
    }

    // query other sensors -- target specific
    sensors.querySensors(0xFF, telemetry);

    int i = 0;
    out_frame[i++] = PUSH_CODE_TELEMETRY_RESPONSE;
    out_frame[i++] = 0; // reserved
    memcpy(&out_frame[i], self_id.pub_key, 6);
    i += 6; // pub_key_prefix
    uint8_t tlen = telemetry.getSize();
    memcpy(&out_frame[i], telemetry.getBuffer(), tlen);
    i += tlen;
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_SEND_BINARY_REQ && len >= 2 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      uint8_t *req_data = &cmd_frame[1 + PUB_KEY_SIZE];
      uint32_t tag, est_timeout;
      int result = sendRequest(*recipient, req_data, len - (1 + PUB_KEY_SIZE), tag, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        pending_req = tag; // match this in onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_HAS_CONNECTION && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    if (hasConnectionTo(pub_key)) {
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND);
    }
  } else if (cmd_frame[0] == CMD_LOGOUT && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    stopConnection(pub_key);
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_GET_CHANNEL && len >= 2) {
    uint8_t channel_idx = cmd_frame[1];
    ChannelDetails channel;
    if (getChannel(channel_idx, channel)) {
      int i = 0;
      out_frame[i++] = RESP_CODE_CHANNEL_INFO;
      out_frame[i++] = channel_idx;
      strcpy((char *)&out_frame[i], channel.name);
      i += 32;
      memcpy(&out_frame[i], channel.channel.secret, 16);
      i += 16; // NOTE: only 128-bit supported
      _serial->writeFrame(out_frame, i);
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND);
    }
  } else if (cmd_frame[0] == CMD_SET_CHANNEL && len >= 2 + 32 + 32) {
    writeErrFrame(ERR_CODE_UNSUPPORTED_CMD); // not supported (yet)
  } else if (cmd_frame[0] == CMD_SET_CHANNEL && len >= 2 + 32 + 16) {
    uint8_t channel_idx = cmd_frame[1];
    ChannelDetails channel;
    StrHelper::strncpy(channel.name, (char *)&cmd_frame[2], 32);
    memset(channel.channel.secret, 0, sizeof(channel.channel.secret));
    memcpy(channel.channel.secret, &cmd_frame[2 + 32], 16); // NOTE: only 128-bit supported
    if (setChannel(channel_idx, channel)) {
      saveChannels();
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // bad channel_idx
    }
  } else if (cmd_frame[0] == CMD_SIGN_START) {
    out_frame[0] = RESP_CODE_SIGN_START;
    out_frame[1] = 0; // reserved
    uint32_t len = MAX_SIGN_DATA_LEN;
    memcpy(&out_frame[2], &len, 4);
    _serial->writeFrame(out_frame, 6);

    if (sign_data) {
      free(sign_data);
    }
    sign_data = (uint8_t *)malloc(MAX_SIGN_DATA_LEN);
    sign_data_len = 0;
  } else if (cmd_frame[0] == CMD_SIGN_DATA && len > 1) {
    if (sign_data == NULL || sign_data_len + (len - 1) > MAX_SIGN_DATA_LEN) {
      writeErrFrame(sign_data == NULL ? ERR_CODE_BAD_STATE : ERR_CODE_TABLE_FULL); // error: too long
    } else {
      memcpy(&sign_data[sign_data_len], &cmd_frame[1], len - 1);
      sign_data_len += (len - 1);
      writeOKFrame();
    }
  } else if (cmd_frame[0] == CMD_SIGN_FINISH) {
    if (sign_data) {
      self_id.sign(&out_frame[1], sign_data, sign_data_len);

      free(sign_data); // don't need sign_data now
      sign_data = NULL;

      out_frame[0] = RESP_CODE_SIGNATURE;
      _serial->writeFrame(out_frame, 1 + SIGNATURE_SIZE);
    } else {
      writeErrFrame(ERR_CODE_BAD_STATE);
    }
  } else if (cmd_frame[0] == CMD_SEND_TRACE_PATH && len > 10 && len - 10 < MAX_PACKET_PAYLOAD-5) {
    uint8_t path_len = len - 10;
    uint8_t flags = cmd_frame[9];
    uint8_t path_sz = flags & 0x03;  // NEW v1.11+
    if ((path_len >> path_sz) > MAX_PATH_SIZE || (path_len % (1 << path_sz)) != 0) { // make sure is multiple of path_sz
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else {
      uint32_t tag, auth;
      memcpy(&tag, &cmd_frame[1], 4);
      memcpy(&auth, &cmd_frame[5], 4);
      auto pkt = createTrace(tag, auth, flags);
      if (pkt) {
        sendDirect(pkt, &cmd_frame[10], path_len);

        uint32_t t = _radio->getEstAirtimeFor(pkt->payload_len + pkt->path_len + 2);
        uint32_t est_timeout = calcDirectTimeoutMillisFor(t, path_len >> path_sz);

        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      } else {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      }
    }
  } else if (cmd_frame[0] == CMD_SET_DEVICE_PIN && len >= 5) {

    // get pin from command frame
    uint32_t pin;
    memcpy(&pin, &cmd_frame[1], 4);

    // ensure pin is zero, or a valid 6 digit pin
    if (pin == 0 || (pin >= 100000 && pin <= 999999)) {
      _prefs.ble_pin = pin;
      savePrefs();
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_GET_CUSTOM_VARS) {
    out_frame[0] = RESP_CODE_CUSTOM_VARS;
    char *dp = (char *)&out_frame[1];
    for (int i = 0; i < sensors.getNumSettings() && dp - (char *)&out_frame[1] < 140; i++) {
      if (i > 0) {
        *dp++ = ',';
      }
      strcpy(dp, sensors.getSettingName(i));
      dp = strchr(dp, 0);
      *dp++ = ':';
      strcpy(dp, sensors.getSettingValue(i));
      dp = strchr(dp, 0);
    }
    _serial->writeFrame(out_frame, dp - (char *)out_frame);
  } else if (cmd_frame[0] == CMD_SET_CUSTOM_VAR && len >= 4) {
    cmd_frame[len] = 0;
    char *sp = (char *)&cmd_frame[1];
    char *np = strchr(sp, ':'); // look for separator char
    if (np) {
      *np++ = 0; // modify 'cmd_frame', replace ':' with null
      bool success = sensors.setSettingValue(sp, np);
      if (success) {
        #if ENV_INCLUDE_GPS == 1
        // Update node preferences for GPS settings
        if (strcmp(sp, "gps") == 0) {
          _prefs.gps_enabled = (np[0] == '1') ? 1 : 0;
          savePrefs();
        } else if (strcmp(sp, "gps_interval") == 0) {
          uint32_t interval_seconds = atoi(np);
          _prefs.gps_interval = constrain(interval_seconds, 0, 86400);
          savePrefs();
        }
        #endif
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      }
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_GET_ADVERT_PATH && len >= PUB_KEY_SIZE+2) {
    // FUTURE use:  uint8_t reserved = cmd_frame[1];
    uint8_t *pub_key = &cmd_frame[2];
    AdvertPath* found = NULL;
    for (int i = 0; i < ADVERT_PATH_TABLE_SIZE; i++) {
      auto p = &advert_paths[i];
      if (memcmp(p->pubkey_prefix, pub_key, sizeof(p->pubkey_prefix)) == 0) {
        found = p;
        break;
      }
    }
    if (found) {
      int i = 0;
      out_frame[i++] = RESP_CODE_ADVERT_PATH;
      memcpy(&out_frame[i], &found->recv_timestamp, 4); i += 4;
      out_frame[i++] = found->path_len;
      i += mesh::Packet::writePath(&out_frame[i], found->path, found->path_len);
      _serial->writeFrame(out_frame, i);
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND);
    }
  } else if (cmd_frame[0] == CMD_GET_STATS && len >= 2) {
    uint8_t stats_type = cmd_frame[1];
    if (stats_type == STATS_TYPE_CORE) {
      int i = 0;
      out_frame[i++] = RESP_CODE_STATS;
      out_frame[i++] = STATS_TYPE_CORE;
      uint16_t battery_mv = board.getBattMilliVolts();
      uint32_t uptime_secs = _ms->getMillis() / 1000;
      uint8_t queue_len = (uint8_t)_mgr->getOutboundTotal();
      memcpy(&out_frame[i], &battery_mv, 2); i += 2;
      memcpy(&out_frame[i], &uptime_secs, 4); i += 4;
      memcpy(&out_frame[i], &_err_flags, 2); i += 2;
      out_frame[i++] = queue_len;
      _serial->writeFrame(out_frame, i);
    } else if (stats_type == STATS_TYPE_RADIO) {
      int i = 0;
      out_frame[i++] = RESP_CODE_STATS;
      out_frame[i++] = STATS_TYPE_RADIO;
      int16_t noise_floor = (int16_t)_radio->getNoiseFloor();
      int8_t last_rssi = (int8_t)radio_driver.getLastRSSI();
      int8_t last_snr = (int8_t)(radio_driver.getLastSNR() * 4); // scaled by 4 for 0.25 dB precision
      uint32_t tx_air_secs = getTotalAirTime() / 1000;
      uint32_t rx_air_secs = getReceiveAirTime() / 1000;
      memcpy(&out_frame[i], &noise_floor, 2); i += 2;
      out_frame[i++] = last_rssi;
      out_frame[i++] = last_snr;
      memcpy(&out_frame[i], &tx_air_secs, 4); i += 4;
      memcpy(&out_frame[i], &rx_air_secs, 4); i += 4;
      _serial->writeFrame(out_frame, i);
    } else if (stats_type == STATS_TYPE_PACKETS) {
      int i = 0;
      out_frame[i++] = RESP_CODE_STATS;
      out_frame[i++] = STATS_TYPE_PACKETS;
      uint32_t recv = radio_driver.getPacketsRecv();
      uint32_t sent = radio_driver.getPacketsSent();
      uint32_t n_sent_flood = getNumSentFlood();
      uint32_t n_sent_direct = getNumSentDirect();
      uint32_t n_recv_flood = getNumRecvFlood();
      uint32_t n_recv_direct = getNumRecvDirect();
      uint32_t n_recv_errors = radio_driver.getPacketsRecvErrors();
      memcpy(&out_frame[i], &recv, 4); i += 4;
      memcpy(&out_frame[i], &sent, 4); i += 4;
      memcpy(&out_frame[i], &n_sent_flood, 4); i += 4;
      memcpy(&out_frame[i], &n_sent_direct, 4); i += 4;
      memcpy(&out_frame[i], &n_recv_flood, 4); i += 4;
      memcpy(&out_frame[i], &n_recv_direct, 4); i += 4;
      memcpy(&out_frame[i], &n_recv_errors, 4); i += 4;
      _serial->writeFrame(out_frame, i);
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG); // invalid stats sub-type
    }
  } else if (cmd_frame[0] == CMD_FACTORY_RESET && memcmp(&cmd_frame[1], "reset", 5) == 0) {
    if (_serial) {
      MESH_DEBUG_PRINTLN("Factory reset: disabling serial interface to prevent reconnects (BLE/WiFi)");
      _serial->disable(); // Phone app disconnects before we can send OK frame so it's safe here
    }
    bool success = _store->formatFileSystem();
    if (success) {
      writeOKFrame();
      delay(1000);
      board.reboot();  // doesn't return
    } else {
      writeErrFrame(ERR_CODE_FILE_IO_ERROR);
    }
  } else if (cmd_frame[0] == CMD_SET_FLOOD_SCOPE_KEY && len >= 2 && cmd_frame[1] == 0) {
    if (len >= 2 + 16) {
      memcpy(send_scope.key, &cmd_frame[2], sizeof(send_scope.key));  // set scope override TransportKey
    } else {
      memset(send_scope.key, 0, sizeof(send_scope.key));  // reset scope override
    }
    send_unscoped = false;
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_SET_FLOOD_SCOPE_KEY && len >= 2 && cmd_frame[1] == 1) {  // ver 12+
    send_unscoped = true;
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_SET_DEFAULT_FLOOD_SCOPE && len >= 1) {
    if (len >= 1+31+16) {
      int n = strlen((char *) &cmd_frame[1]);
      if (strcmp((char *) &cmd_frame[1], AUTOSCOPE_AUTO_WORD) == 0) {
        _prefs.default_scope_auto = AUTOSCOPE_DEFS_LEARNED;   // learn; the value held is kept until a better one is heard
        if (autoscope_asked_at == 0 || millisHasNowPassed(autoscope_asked_at + AUTOSCOPE_ASK_MIN_MILLIS)) {
          sendAutoScopeReq();   // the app's "check now"
        }
        savePrefs();
        writeOKFrame();
      } else if (n > 0 && n < 31) {
        strcpy(_prefs.default_scope_name, (char *) &cmd_frame[1]);
        memcpy(_prefs.default_scope_key, &cmd_frame[1+31], 16);
        _prefs.default_scope_auto = AUTOSCOPE_DEFS_PINNED;   // set by the owner: pinned
        savePrefs();
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      }
    } else {
      memset(_prefs.default_scope_name, 0, sizeof(_prefs.default_scope_name));  // set default scope to null
      memset(_prefs.default_scope_key, 0, sizeof(_prefs.default_scope_key));
      _prefs.default_scope_auto = AUTOSCOPE_DEFS_OFF;   // cleared by the owner: no region, no learning
      savePrefs();
      writeOKFrame();
    }
  } else if (cmd_frame[0] == CMD_GET_DEFAULT_FLOOD_SCOPE) {
    out_frame[0] = RESP_CODE_DEFAULT_FLOOD_SCOPE;
    bool learning = autoScopeLearning();
    if (strlen(_prefs.default_scope_name) > 0 || learning) {
      // learning with nothing learned yet: the name "<auto>" and a null key (sends stay unscoped)
      memset(&out_frame[1], 0, 31+16);
      strcpy((char *) &out_frame[1], _prefs.default_scope_name[0] ? _prefs.default_scope_name : AUTOSCOPE_AUTO_WORD);
      if (_prefs.default_scope_name[0]) memcpy(&out_frame[1+31], _prefs.default_scope_key, 16);
      out_frame[1+31+16] = learning ? AUTOSCOPE_DEFS_LEARNED : AUTOSCOPE_DEFS_PINNED;
      _serial->writeFrame(out_frame, 1+31+16+1);
    } else {
      _serial->writeFrame(out_frame, 1);   // no name or key means null
    }
  } else if (cmd_frame[0] == CMD_SEND_CONTROL_DATA && len >= 2 && (cmd_frame[1] & 0x80) != 0) {
    auto resp = createControlData(&cmd_frame[1], len - 1);
    if (resp) {
      sendZeroHop(resp);
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL);
    }
  } else if (cmd_frame[0] == CMD_SET_AUTOADD_CONFIG) {
    _prefs.autoadd_config = cmd_frame[1];
    if (len >= 3) {
      _prefs.autoadd_max_hops = min(cmd_frame[2], (uint8_t)64);
    }
    savePrefs();
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_GET_AUTOADD_CONFIG) {
    int i = 0;
    out_frame[i++] = RESP_CODE_AUTOADD_CONFIG;
    out_frame[i++] = _prefs.autoadd_config;
    out_frame[i++] = _prefs.autoadd_max_hops;
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_GET_ALLOWED_REPEAT_FREQ) {
    int i = 0;
    out_frame[i++] = RESP_ALLOWED_REPEAT_FREQ;
    for (int k = 0; k < sizeof(repeat_freq_ranges)/sizeof(repeat_freq_ranges[0]) && i + 8 < sizeof(out_frame); k++) {
      auto r = &repeat_freq_ranges[k];
      memcpy(&out_frame[i], &r->lower_freq, 4); i += 4;
      memcpy(&out_frame[i], &r->upper_freq, 4); i += 4;
    }
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_SEND_RAW_PACKET && len >= 4) {
    auto pkt = obtainNewPacket();
    if (pkt) {
      uint8_t priority = cmd_frame[1];
      if (tryParsePacket(pkt, &cmd_frame[2], len - 2)) {
        sendPacket(pkt, priority, 0);
        writeOKFrame();
      } else {
        releasePacket(pkt);
        writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      }
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL);
    }
  } else {
    writeErrFrame(ERR_CODE_UNSUPPORTED_CMD);
    MESH_DEBUG_PRINTLN("ERROR: unknown command: %02X", cmd_frame[0]);
  }
}

static bool save_filter(const ContactInfo& c) {
  return c.type != ADV_TYPE_NONE;   // don't save the transient/anon entries
}

void MyMesh::saveContacts() {
  _store->saveContacts(this, save_filter);
}

void MyMesh::enterCLIRescue() {
  _cli_rescue = true;
  cli_command[0] = 0;
  Serial.println("========= CLI Rescue =========");
}

bool MyMesh::handleCommand(const char* command, uint32_t sender_timestamp, char* reply) {
  while (*command == ' ') command++; // skip leading spaces

  if (strlen(command) > 4 && command[2] == '|') { // optional prefix (for companion radio CLI)
    memcpy(reply, command, 3);                    // reflect the prefix back
    reply += 3;
    *reply = 0;
    command += 3;
  }

  if (_prefs.getRadioPrefs()->handleCommand(command, sender_timestamp, reply)) {  // is radio CLI command?
    _power_rx_applied = 0xFF;   // it may have set the radio
    if (_prefs.getRadioPrefs()->isDirty()) { savePrefs(); }
    return true;
  }

  if (_prefs.getGpsPrefs()->handleCommand(command, sensors, reply)) {
    if (_prefs.getGpsPrefs()->isDirty()) { savePrefs(); }
    return true;
  }

  // hook for variant-specific CLI processing
  if (board.handleCommand(command, sender_timestamp, reply)) {
    if (_prefs.isDirty()) { savePrefs(); }
    return true;
  }

  // lou: blocked senders (helpers/BlockList.h). `block`, `block key <hex>`, `block name <name>`,
  // `block del <n>`, `block clear`.
  if (strcmp(command, "block") == 0) {
    int used = sprintf(reply, "> %d of %d", _blocked.count(), BLOCK_MAX_ENTRIES);
    for (int n = 0; n < _blocked.count() && used < 100; n++) {
      used += sprintf(reply + used, "; ");
      used += blockFormat(n, *_blocked.at(n), reply + used, 140 - used);
    }
    return true;
  }
  if (memcmp(command, "block ", 6) == 0) {
    const char* rest = &command[6];
    int result = -1;
    if (memcmp(rest, "key ", 4) == 0) {
      uint8_t key[BLOCK_DATA_LEN];
      int len = blockHexToBytes(rest + 4, key, sizeof(key));
      result = len < 0 ? 3 : _blocked.add(BLOCK_KIND_KEY, key, len);
    } else if (memcmp(rest, "name ", 5) == 0) {
      result = _blocked.addName(rest + 5);
    } else if (memcmp(rest, "del ", 4) == 0 && rest[4] >= '0' && rest[4] <= '9' && rest[5] == 0) {
      result = _blocked.remove(rest[4] - '0') ? 0 : 4;
    } else if (strcmp(rest, "clear") == 0) {
      _blocked.clear();
      result = 0;
    } else if (memcmp(rest, "show ", 5) == 0 && rest[5] >= '0' && rest[5] <= '9' && rest[6] == 0) {
      // one entry whole: the list's own line cuts off what does not fit
      const BlockEntry* entry = _blocked.at(rest[5] - '0');
      if (entry == NULL) {
        strcpy(reply, "Error, no such entry");
      } else {
        strcpy(reply, "> ");
        blockFormat(rest[5] - '0', *entry, reply + 2, 120);
      }
      return true;
    }
    if (result == 0) {
      saveBlocked();
      sprintf(reply, "> %d of %d", _blocked.count(), BLOCK_MAX_ENTRIES);
    } else {
      strcpy(reply, result == 1 ? "Error, already blocked" : result == 2 ? "Error, the list is full" :
                    result == 3 ? "Error, a key is 12 to 64 hex digits, a name 1 to 32 bytes" :
                    result == 4 ? "Error, no such entry" : "Error, use: block key <hex>|name <name>|show <n>|del <n>|clear");
    }
    return true;
  }

  // lou: what this radio is and has, for an app (helpers/LouCompanion.h, docs/companion-lou.md).
  if (strcmp(command, "lou") == 0) {
    LouStatus status;
    status.family = POWER_FAMILY_HERE;
    status.power_stored = _prefs.lou_power;
    status.pm_supported = _lou_pm;
    status.wifi_active = _lou_wifi;
    status.usb_host = _lou_usb;
    status.gps_fixing = _lou_gps;
    status.repeating = _prefs.isRepeatEn();
    status.region_state = _prefs.default_scope_auto;
    status.region_named = _prefs.default_scope_name[0] != 0;
    status.lowbatt_mv = _prefs.lou_lowbatt;
    status.has = "power,lowbatt,region,block,privacy,sos,quiet,resend,waitsave,bootquick,regionsave"
  #ifdef ENABLE_USB_INTERFACE
      ",usb"
  #endif
  #ifdef ENABLE_WIFI_INTERFACE
      ",wifi"
  #endif
      ;
    louStatusLine(status, reply, 160);
    return true;
  }

  // lou: an alarm on #sos (helpers/SosMessage.h). `sos`, `sos <lat>,<lon>`, `sos clear`.
  // Each is one transmission, sent because the owner asked for it; at most one a minute.
  if (strcmp(command, "sos") == 0 || memcmp(command, "sos ", 4) == 0) {
  #ifndef BATT_MIN_MILLIVOLTS
    #define BATT_MIN_MILLIVOLTS 3000
  #endif
  #ifndef BATT_MAX_MILLIVOLTS
    #define BATT_MAX_MILLIVOLTS 4200
  #endif
    const char* rest = command[3] ? &command[4] : "";
    bool clear = strcmp(rest, "clear") == 0;
    SosLimiter& limiter = clear ? _sos_clear_limit : _sos_limit;
    uint32_t now = millis();
    int pct = sosBattery();
    char text[SOS_TEXT_MAX];
    if (clear) {
      sosAllClearText(pct, text, sizeof(text));
    } else {
      // The exact position, never the rounded one. The app's, when it hands one over; else the
      // radio's own, and only from a fix it holds now: a place set by hand long ago is not where
      // the owner is.
      double lat = 0, lon = 0;
      bool has = false;
      if (rest[0]) {
        if (!sosParsePosition(rest, &lat, &lon)) {
          strcpy(reply, "Error, use: sos | sos <lat>,<lon> | sos clear");
          return true;
        }
        has = true;
      } else {
        LocationProvider* gps = sensors.getLocationProvider();
        if (_prefs.gps_enabled && gps != NULL && gps->isValid()) {
          lat = sensors.node_lat;
          lon = sensors.node_lon;
          has = true;
        }
      }
      sosText(has, lat, lon, pct, text, sizeof(text));
    }
    uint32_t wait = limiter.waitSeconds(now);
    if (wait > 0) {
      sprintf(reply, "Error, sent less than a minute ago, wait %u s", (unsigned)wait);
    } else if (!sendOnSosChannel(text)) {
      strcpy(reply, "Error, not sent");
    } else {
      limiter.sent(now);
      sprintf(reply, "> sent: %s", text);
      // An alarm without a position waits up to 10 minutes for a fix and then sends once more,
      // with it (L22-C10c); an all-clear or an alarm with a position ends that wait.
      if (_sos_fix.waiting()) sosFixEnd();
      if (!clear && strstr(text, "no GPS") != NULL && sensors.getLocationProvider() != NULL) {
        bool was_off = !_prefs.gps_enabled;
        if (was_off) sensors.setSettingValue("gps", "1");   // for this wait only, not saved
        _sos_fix.start(now, was_off);
      }
    }
    return true;
  }

  // lou: quieter notifications (helpers/QuietNotify.h). `get quiet`, `set quiet.app on|off`,
  // `set quiet.hours off|HH:MM-HH:MM` (local time, by the tz setting).
  if (strcmp(command, "get quiet") == 0) {
    QuietSettings s = { _prefs.lou_quiet_app != 0, _prefs.lou_quiet_from, _prefs.lou_quiet_to };
    strcpy(reply, "> ");
    quietFormat(s, reply + 2, 60);
    return true;
  }
  if (memcmp(command, "set quiet.app ", 14) == 0) {
    const char* value = &command[14];
    if (strcmp(value, "on") != 0 && strcmp(value, "off") != 0) {
      strcpy(reply, "Error, use on or off");
    } else {
      _prefs.lou_quiet_app = value[1] == 'n';
      savePrefs();
      sprintf(reply, "> %s", value);
    }
    return true;
  }
  if (memcmp(command, "set quiet.hours ", 16) == 0) {
    const char* value = &command[16];
    uint16_t from = QUIET_NO_TIME, to = QUIET_NO_TIME;
    if (strcmp(value, "off") != 0 && !quietParseHours(value, &from, &to)) {
      strcpy(reply, "Error, use off or HH:MM-HH:MM");
    } else {
      _prefs.lou_quiet_from = from;
      _prefs.lou_quiet_to = to;
      savePrefs();
      sprintf(reply, "> %s", value);
    }
    return true;
  }

  // lou: the radio tries private messages again (helpers/MessageResend.h). `get resend`, `set resend 0..5`.
  if (strcmp(command, "get resend") == 0) {
    sprintf(reply, "> %u (%d waiting)", (unsigned)_prefs.lou_resend, _resends.pending());
    return true;
  }
  if (memcmp(command, "set resend ", 11) == 0) {
    const char* value = &command[11];
    if (value[0] < '0' || value[0] > '9' || value[1] != 0 || !resendSettingOk(value[0] - '0')) {
      sprintf(reply, "Error, use 0 to %d", RESEND_MAX_EXTRA);
    } else {
      _prefs.lou_resend = (uint8_t)(value[0] - '0');
      savePrefs();
      sprintf(reply, "> %u", (unsigned)_prefs.lou_resend);
    }
    return true;
  }

  // lou: quick start-up (helpers/BootQuick.h). `get boot.quick`, `set boot.quick on|off`; from the next start.
  if (strcmp(command, "get boot.quick") == 0) {
    strcpy(reply, bootQuickOn(_prefs.lou_boot_quick) ? "> on" : "> off");
    return true;
  }
  if (memcmp(command, "set boot.quick ", 15) == 0) {
    int on = bootQuickParse(&command[15]);
    if (on < 0) {
      strcpy(reply, "Error, use on or off");
    } else {
      _prefs.lou_boot_quick = (uint8_t)on;
      savePrefs();
      strcpy(reply, on ? "> on, from the next start" : "> off, from the next start");
    }
    return true;
  }

  // lou: a learned region on flash too (helpers/RegionSave.h). `get region.save`, `set region.save on|off`.
  if (strcmp(command, "get region.save") == 0) {
    strcpy(reply, _prefs.lou_region_save ? "> on: a learned region is written at most every 10 min"
                                         : "> off: relearned after a start, ~1 min where repeaters answer, else 5-10 min");
    return true;
  }
  if (memcmp(command, "set region.save ", 16) == 0) {
    int on = regionSaveParse(&command[16]);
    if (on < 0) {
      strcpy(reply, "Error, use on or off");
    } else {
      _prefs.lou_region_save = (uint8_t)on;
      savePrefs();
      strcpy(reply, on ? "> on" : "> off");
    }
    return true;
  }

  // lou: the lazy save of waiting messages (helpers/WaitingMessages.h). `get waiting.save`,
  // `set waiting.save off|<1..60 minutes>`.
  if (strcmp(command, "get waiting.save") == 0) {
    if (_prefs.lou_waiting_save == 0) strcpy(reply, "> off");
    else sprintf(reply, "> %u min (%d waiting)", (unsigned)_prefs.lou_waiting_save, offline_queue_len);
    return true;
  }
  if (memcmp(command, "set waiting.save ", 17) == 0) {
    const char* value = &command[17];
    int minutes = strcmp(value, "off") == 0 ? 0 : (value[0] >= '0' && value[0] <= '9' ? atoi(value) : -1);
    if (!waitingSaveSettingOk(minutes)) {
      sprintf(reply, "Error, use off or 1 to %d (minutes)", WAITING_SAVE_MAX_MINUTES);
    } else {
      _prefs.lou_waiting_save = (uint8_t)minutes;
      savePrefs();
      if (minutes > 0) _waiting_save.changed(millis(), _prefs.lou_waiting_save);   // the list as it is now
      if (minutes == 0) strcpy(reply, "> off"); else sprintf(reply, "> %d min", minutes);
    }
    return true;
  }

  // lou: position privacy (helpers/PositionRounding.h). `get pos.round`, `set pos.round off|100|500|1000`.
  if (strcmp(command, "get pos.round") == 0) {
    if (_prefs.lou_pos_round == 0) strcpy(reply, "> off"); else sprintf(reply, "> %u m", (unsigned)_prefs.lou_pos_round);
    return true;
  }
  if (memcmp(command, "set pos.round ", 14) == 0) {
    const char* value = &command[14];
    uint32_t metres = strcmp(value, "off") == 0 ? 0 : strcmp(value, "100") == 0 ? 100 : strcmp(value, "500") == 0 ? 500 :
                      strcmp(value, "1000") == 0 ? 1000 : 1;
    if (!positionRoundingOk(metres)) {
      strcpy(reply, "Error, use off, 100, 500 or 1000 (metres)");
    } else {
      _prefs.lou_pos_round = (uint16_t)metres;
      savePrefs();
      if (metres == 0) strcpy(reply, "> off"); else sprintf(reply, "> %u m", (unsigned)metres);
    }
    return true;
  }

  // lou: the low-battery power-off (helpers/LowBattery.h). `get lowbatt`, `set lowbatt <mV>|off`.
  if (strcmp(command, "get lowbatt") == 0) {
    if (_prefs.lou_lowbatt == 0) strcpy(reply, "> off");
    else sprintf(reply, "> %u mV (battery %u mV, warn from %u mV)", (unsigned)_prefs.lou_lowbatt,
                 (unsigned)board.getBattMilliVolts(), (unsigned)(_prefs.lou_lowbatt + LOWBATT_WARN_ABOVE_MV));
    return true;
  }
  if (memcmp(command, "set lowbatt ", 12) == 0) {
    const char* value = &command[12];
    uint32_t mv = strcmp(value, "off") == 0 ? 0 : (uint32_t)atol(value);
    bool digits = value[0] != 0;
    for (const char* c = value; *c && strcmp(value, "off") != 0; c++) if (*c < '0' || *c > '9') digits = false;
    if (!digits || !lowBatteryThresholdOk(mv)) {
      sprintf(reply, "Error, use off or %d to %d (mV)", LOWBATT_MIN_MV, LOWBATT_MAX_MV);
    } else {
      _prefs.lou_lowbatt = (uint16_t)mv;
      savePrefs();
      if (mv == 0) strcpy(reply, "> off"); else sprintf(reply, "> %u mV", (unsigned)mv);
    }
    return true;
  }

  // lou: power saving (helpers/CompanionPower.h). `power`, `power off|recommended|extreme`,
  // `set power.<switch> on|off`, `set power.rx off|on|deep`.
  if (strcmp(command, "power") == 0) {
    powerFormat(_prefs.lou_power, POWER_FAMILY_HERE, reply, 140);
    return true;
  }
  if (memcmp(command, "power ", 6) == 0) {
    if (powerSetProfile(&command[6], POWER_FAMILY_HERE, &_prefs.lou_power)) {
      savePrefs();
      powerFormat(_prefs.lou_power, POWER_FAMILY_HERE, reply, 140);
    } else {
      strcpy(reply, "Error, use: power off|recommended|extreme");
    }
    return true;
  }
  if (memcmp(command, "set power.", 10) == 0) {
    char name[12];
    const char* value = strchr(&command[10], ' ');
    size_t n = value ? (size_t)(value - &command[10]) : 0;
    int r = 1;
    if (value && n < sizeof(name)) {
      memcpy(name, &command[10], n);
      name[n] = 0;
      r = powerSetSwitch(name, value + 1, POWER_FAMILY_HERE, &_prefs.lou_power);
    }
    if (r == 0) {
      savePrefs();
      powerFormat(_prefs.lou_power, POWER_FAMILY_HERE, reply, 140);
    } else {
      strcpy(reply, r == 2 ? "Error, use on or off (rx: off, on, deep)" : r == 3 ? "Error, this board has no such switch" : "Error, unknown switch");
    }
    return true;
  }

#ifdef LOU_TEST_COMMANDS
  // lou: bench-only commands, never in a release image (scripts/build-matrix.sh refuses the flag).
  // `test file <path>`: whether a file is there and its size. `test save waiting`: what a power-off
  // saves. `test damage key|prefs`: the first copy cut to half its size, for the second copies.
  if (memcmp(command, "test file ", 10) == 0) {
    File f = _store->openRead(&command[10]);
    if (!f) { strcpy(reply, "> missing"); return true; }
    sprintf(reply, "> %u bytes", (unsigned)f.size());
    f.close();
    return true;
  }
#if defined(ESP32)
  // `test poweroff restart`: what `poweroff` does up to the deep sleep (the save, the radio off, the
  // serial flush), then a restart instead of the sleep, to tell the two apart without a hand on the
  // reset button (backlog L22-X30).
  if (strcmp(command, "test poweroff restart") == 0) {
    saveWaitingMessages();
    radio_driver.powerOff();
    Serial.flush();
    delay(100);
    esp_restart();
    return true;
  }
#endif
  if (strcmp(command, "test save waiting") == 0) {
    saveWaitingMessages();
    sprintf(reply, "> saved %d waiting", offline_queue_len);
    return true;
  }
  if (strcmp(command, "test damage key") == 0 || strcmp(command, "test damage prefs") == 0) {
    const char* name = command[12] == 'k' ? "/identity/_main.id" : "/prefs.json";
    File in = _store->openRead(name);
    if (!in) { strcpy(reply, "> missing"); return true; }
    size_t half = in.size() / 2;
    static uint8_t keep[512];
    size_t n = in.read(keep, half < sizeof(keep) ? half : sizeof(keep));
    in.close();
    File out = _store->openForWrite(name);
    if (!out) { strcpy(reply, "Error, cannot write"); return true; }
    out.write(keep, n);
    out.close();
    sprintf(reply, "> %s cut to %u bytes", name, (unsigned)n);
    return true;
  }
#endif

  if (strcmp(command, "reboot") == 0) {
    board.reboot(); // doesn't return
    return true;
  }

  if (strcmp(command, "poweroff") == 0 || strcmp(command, "shutdown") == 0) {
    saveWaitingMessages();   // lou
    board.powerOff(); // doesn't return
    return true;
  }

  if (memcmp(command, "set name ", 9) == 0) {
    if (AdvertDataParser::isValidName(&command[9])) {
      StrHelper::strncpy(_prefs.node_name, &command[9], sizeof(_prefs.node_name));
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, bad chars");
    }
    return true;
  }
  if (strcmp(command, "get name") == 0) {
    sprintf(reply, "> %s", _prefs.node_name);
    return true;
  }

#ifdef PIN_BUZZER
  if (strcmp(command, "get buzzer") == 0) {
    sprintf(reply, "> %s", _prefs.buzzer_quiet ? "off" : "on");
    return true;
  }
  if (memcmp(command, "set buzzer ", 11) == 0) {
    if (strcmp(&command[11], "on") == 0 || strcmp(&command[11], "off") == 0) {
      _prefs.buzzer_quiet = strcmp(&command[11], "off") == 0;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error: state must be on or off");
    }
    return true;
  }
#endif

  if (memcmp(command, "set pin ", 8) == 0) {
    _prefs.ble_pin = atoi(&command[8]);
    savePrefs();
    sprintf(reply, "> pin is now %06d", _prefs.ble_pin);
    return true;
  }
  if (strcmp(command, "set ble.name") == 0) {
    _prefs.ble_name[0] = 0;
    savePrefs();
    sprintf(reply, "> BLE name reset to %s%s (reboot to apply)", BLE_NAME_PREFIX, _prefs.node_name);
    return true;
  }
  if (memcmp(command, "set ble.name ", 13) == 0) {
    if (AdvertDataParser::isValidName(&command[13])) {
      StrHelper::strncpy(_prefs.ble_name, &command[13], sizeof(_prefs.ble_name));
      savePrefs();
      sprintf(reply, "> BLE name is now %s (reboot to apply)", _prefs.ble_name);
    } else {
      strcpy(reply, "Error, bad chars");
    }
    return true;
  }
  if (strcmp(command, "get ble.name") == 0) {
    if (_prefs.ble_name[0]) {
      sprintf(reply, "> %s", _prefs.ble_name);
    } else {
      sprintf(reply, "> %s%s", BLE_NAME_PREFIX, _prefs.node_name);
    }
    return true;
  }

#ifdef ENABLE_WIFI_INTERFACE
  if (memcmp(command, "set wifi.ssid ", 14) == 0) {
    StrHelper::strncpy(_prefs.wifi_ssid, &command[14], sizeof(_prefs.wifi_ssid));
    savePrefs();
    sprintf(reply, "> wifi.ssid is now %s (set wifi.pwd too, then reboot)", _prefs.wifi_ssid);
    return true;
  }
  if (memcmp(command, "set wifi.pwd ", 13) == 0) {
    StrHelper::strncpy(_prefs.wifi_pwd, &command[13], sizeof(_prefs.wifi_pwd));
    savePrefs();
    strcpy(reply, "> wifi.pwd updated (reboot to apply)");
    return true;
  }
  if (strcmp(command, "get wifi.pwd") == 0) {
    sprintf(reply, "> %s", _prefs.wifi_pwd);
    return true;
  }
  if (strcmp(command, "set wifi.clear") == 0) {
    _prefs.wifi_ssid[0] = 0;
    _prefs.wifi_pwd[0] = 0;
    savePrefs();
    strcpy(reply, "> wifi config cleared (reboot to apply)");
    return true;
  }
  if (strcmp(command, "get wifi.ssid") == 0) {
    sprintf(reply, "> %s", _prefs.getWifiSSID()[0] ? _prefs.getWifiSSID() : "(not set)");
    return true;
  }
  if (memcmp(command, "set wifi.enabled ", 17) == 0) {
    _prefs.wifi_enabled = atoi(&command[17]) ? 1 : 0;
    savePrefs();
    sprintf(reply, "> wifi.enabled is now %d (reboot to apply)", _prefs.wifi_enabled);
    return true;
  }
  if (strcmp(command, "get wifi.enabled") == 0) {
    sprintf(reply, "> %d", _prefs.wifi_enabled);
    return true;
  }
  if (strcmp(command, "get wifi.status") == 0) {
    strcpy(reply, WiFi.status() == WL_CONNECTED ? "> connected" : "> disconnected");
    return true;
  }
  if (strcmp(command, "get wifi.ip") == 0) {
    if (WiFi.status() == WL_CONNECTED) {
      sprintf(reply, "> %s", WiFi.localIP().toString().c_str());
    } else {
      strcpy(reply, "> (not connected)");
    }
    return true;
  }
#endif

  if (strcmp(command, "board") == 0) {
    strcpy(reply, board.getManufacturerName());
    return true;
  }

  if (strcmp(command, "ver") == 0) {
    sprintf(reply, "%s (Build: %s)", FIRMWARE_VERSION, FIRMWARE_BUILD_DATE);
    return true;
  }

  if (memcmp(command, "set adc.multiplier ", 19) == 0) {   // same as CommonCLI
    float mult = atof(&command[19]);
    if (mult < 0.0f || mult > 10.0f) {
      strcpy(reply, "Error, must be from 0 to 10");
    } else if (board.setAdcMultiplier(mult)) {
      _prefs.adc_multiplier = mult;
      savePrefs();
      if (mult == 0.0f) {
        strcpy(reply, "OK - using default board multiplier");
      } else {
        sprintf(reply, "OK - multiplier set to %.3f", mult);
      }
    } else {
      strcpy(reply, "Error: unsupported");
    }
    return true;
  }
  if (strcmp(command, "get adc.multiplier") == 0) {
    float mult = board.getAdcMultiplier();
    if (mult == 0.0f) {
      strcpy(reply, "Error: unsupported");
    } else {
      sprintf(reply, "> %.3f", mult);
    }
    return true;
  }

  if (strcmp(command, "get tz.offset") == 0) {
    float q = _prefs.tz_offset * 4;
    sprintf(reply, (q == (int)q && ((int)q & 1)) ? "> %.2f" : "> %.1f", _prefs.tz_offset);
    return true;
  }
  if (memcmp(command, "set tz.offset ", 14) == 0) {
    float tz = atof(&command[14]);
    if (tz < -12 || tz > 14) {
      strcpy(reply, "Error, must be from -12 to +14");
    } else {
      _prefs.tz_offset = tz;
      savePrefs();
      strcpy(reply, "OK");
    }
    return true;
  }
#ifdef DISPLAY_CLASS
  if (memcmp(command, "set ui.show_clock", 17) == 0) {
    _prefs.ui_show_clock = atoi(&command[17]) ? 1 : 0;
    savePrefs();
    sprintf(reply, "> now %d", _prefs.ui_show_clock);
    return true;
  }
  if (memcmp(command, "set ui.auto_off_delay", 21) == 0) {
    _prefs.ui_auto_off_delay = atoi(&command[21]);
    savePrefs();
    sprintf(reply, "> now %d seconds", _prefs.ui_auto_off_delay);
    return true;
  }
  if (memcmp(command, "set ui.backlight_delay", 22) == 0) {
    _prefs.ui_backlight_delay = atoi(&command[22]);
    savePrefs();
    if (_prefs.ui_backlight_delay >= 0)    
      sprintf(reply, "> now %d seconds", _prefs.ui_backlight_delay);
    else if (_prefs.ui_backlight_delay == -1)
      sprintf(reply, "> now always on (-1)");
    else
      sprintf(reply, "> now disabled (<-1)");
    return true;
  }
  if (memcmp(command, "set ui.backlight_on_keys", 24) == 0) {
    _prefs.ui_backlight_on_keys = atoi(&command[24]);
    savePrefs();
    sprintf(reply, "> now %d", _prefs.ui_backlight_on_keys);
    return true;
  }
  if (memcmp(command, "set ui.backlight_on_msgs", 24) == 0) {
    _prefs.ui_backlight_on_msgs = atoi(&command[24]);
    savePrefs();
    sprintf(reply, "> now %d", _prefs.ui_backlight_on_msgs);
    return true;
  }
  if (memcmp(command, "set ui.auto_off_blank", 21) == 0) {
    _prefs.ui_auto_off_blank = atoi(&command[21]);
    savePrefs();
    sprintf(reply, "> now %d", _prefs.ui_auto_off_blank);
    return true;
  }
  if (memcmp(command, "set ui.auto_off_keep_msgs", 25) == 0) {
    _prefs.ui_auto_off_keep_msgs = atoi(&command[25]);
    savePrefs();
    sprintf(reply, "> now %d", _prefs.ui_auto_off_keep_msgs);
    return true;
  }
  if (memcmp(command, "set ui.max_partial", 18) == 0) {
    _prefs.ui_max_partial = atoi(&command[18]);
    savePrefs();
    sprintf(reply, "> now %d (applied at next screen wakeup)", _prefs.ui_max_partial);
    return true;
  }
  if (memcmp(command, "set ui.nd_name", 14) == 0) {
    _prefs.ui_nd_name = atoi(&command[14]);
    savePrefs();
    sprintf(reply, "> ui.nd_name is now %d", _prefs.ui_nd_name);
    return true;
  }
  if (memcmp(command, "set ui.gps_action", 17) == 0) {
    const char* v = &command[17];
    while (*v == ' ') v++;
    _prefs.ui_gps_action = (memcmp(v, "once", 4) == 0 || memcmp(v, "trigger", 7) == 0 || *v == '1') ? 1 : 0;   // anything else: toggle
    savePrefs();
    sprintf(reply, "> now %s", _prefs.ui_gps_action ? "once" : "toggle");
    return true;
  }
  if (memcmp(command, "get ui.gps_action", 17) == 0) {
    sprintf(reply, "> %s", _prefs.ui_gps_action ? "once" : "toggle");
    return true;
  }
  if (memcmp(command, "get ui.show_clock", 17) == 0) {
    sprintf(reply, "> %d", _prefs.ui_show_clock);
    return true;
  }
  if (memcmp(command, "get ui.auto_off_delay", 21) == 0) {
    sprintf(reply, "> %d seconds", _prefs.ui_auto_off_delay);
    return true;
  }
  if (memcmp(command, "get ui.backlight_delay", 22) == 0) {
    if (_prefs.ui_backlight_delay >= 0)    
      sprintf(reply, "> %d seconds", _prefs.ui_backlight_delay);
    else if (_prefs.ui_backlight_delay == -1)
      sprintf(reply, "> always on (-1)");
    else
      sprintf(reply, "> disabled (<-1)");
    return true;
  }
  if (memcmp(command, "get ui.backlight_on_keys", 24) == 0) {
    sprintf(reply, "> %d", _prefs.ui_backlight_on_keys);
    return true;
  }
  if (memcmp(command, "get ui.backlight_on_msgs", 24) == 0) {
    sprintf(reply, "> %d", _prefs.ui_backlight_on_msgs);
    return true;
  }
  if (memcmp(command, "get ui.auto_off_blank", 21) == 0) {
    sprintf(reply, "> %d", _prefs.ui_auto_off_blank);
    return true;
  }
  if (memcmp(command, "get ui.auto_off_keep_msgs", 25) == 0) {
    sprintf(reply, "> %d", _prefs.ui_auto_off_keep_msgs);
    return true;
  }
  if (memcmp(command, "get ui.max_partial", 18) == 0) {
    sprintf(reply, "> %d", _prefs.ui_max_partial);
    return true;
  }
  if (memcmp(command, "get ui.nd_name", 14) == 0) {
    sprintf(reply, "> %d", _prefs.ui_nd_name);
    return true;
  }
#endif

  return false;  // not handled
}

void MyMesh::checkCLIRescueCmd() {
  int len = strlen(cli_command);
  // `cli_command` must stay NUL-terminated within its bounds. If it ever isn't,
  // strlen() above can return >= sizeof(cli_command) and the loop below would
  // then index past the buffer, so clamp defensively.
  if (len >= (int)sizeof(cli_command)) {
    cli_command[0] = 0;
    len = 0;
  }
  while (Serial.available() && len < sizeof(cli_command)-1) {
    char c = Serial.read();
    if (c != '\n') {
      cli_command[len++] = c;
      cli_command[len] = 0;
    }
    Serial.print(c);  // echo
  }
  if (len == sizeof(cli_command)-1) {  // buffer full: treat as a completed line
    cli_command[sizeof(cli_command)-2] = '\r';  // place end-of-line marker inside the buffer
    cli_command[sizeof(cli_command)-1] = 0;     // keep the buffer NUL-terminated
  }

  if (len > 0 && cli_command[len - 1] == '\r') {  // received complete line
    cli_command[len - 1] = 0;  // replace newline with C string null terminator

    reply_buf[0] = 0;
    if (handleCommand(cli_command, 0, reply_buf)) {
      // command was handled, print reply output
      Serial.print("  "); Serial.print(reply_buf); Serial.println();
    } else if (strcmp(cli_command, "rebuild") == 0) {
      bool success = _store->formatFileSystem();
      if (success) {
        _store->saveMainIdentity(self_id);
        savePrefs();
        saveContacts();
        saveChannels();
        Serial.println("  > erase and rebuild done");
      } else {
        Serial.println("  Error: erase failed");
      }
    } else if (strcmp(cli_command, "erase") == 0) {
      bool success = _store->formatFileSystem();
      if (success) {
        Serial.println("  > erase done");
      } else {
        Serial.println("  Error: erase failed");
      }
    } else if (memcmp(cli_command, "ls", 2) == 0) {

      // get path from command e.g: "ls /adafruit"
      const char *path = &cli_command[3];

      bool is_fs2 = false;
      if (memcmp(path, "UserData/", 9) == 0) {
        path += 8; // skip "UserData"
      } else if (memcmp(path, "ExtraFS/", 8) == 0) {
        path += 7; // skip "ExtraFS"
        is_fs2 = true;
      }
      Serial.printf("Listing files in %s\n", path);

      // log each file and directory
      File root = _store->openRead(path);
      if (is_fs2 == false) {
        if (root) {
          File file = root.openNextFile();
          while (file) {
            if (file.isDirectory()) {
              Serial.printf("[dir]  UserData%s/%s\n", path, file.name());
            } else {
              Serial.printf("[file] UserData%s/%s (%d bytes)\n", path, file.name(), file.size());
            }
            // move to next file
            file = root.openNextFile();
          }
          root.close();
        }
      }

      if (is_fs2 == true || strlen(path) == 0 || strcmp(path, "/") == 0) {
        if (_store->getSecondaryFS() != nullptr) {
          File root2 = _store->openRead(_store->getSecondaryFS(), path);
          File file = root2.openNextFile();
          while (file) {
            if (file.isDirectory()) {
              Serial.printf("[dir]  ExtraFS%s/%s\n", path, file.name());
            } else {
              Serial.printf("[file] ExtraFS%s/%s (%d bytes)\n", path, file.name(), file.size());
            }
            // move to next file
            file = root2.openNextFile();
          }
          root2.close();
        }
      }
    } else if (memcmp(cli_command, "cat", 3) == 0) {

      // get path from command e.g: "cat /contacts3"
      const char *path = &cli_command[4];

      bool is_fs2 = false;
      if (memcmp(path, "UserData/", 9) == 0) {
        path += 8; // skip "UserData"
      } else if (memcmp(path, "ExtraFS/", 8) == 0) {
        path += 7; // skip "ExtraFS"
        is_fs2 = true;
      } else {
        Serial.println("Invalid path provided, must start with UserData/ or ExtraFS/");
        cli_command[0] = 0;
        return;
      }

      // log file content as hex
      File file = _store->openRead(path);
      if (is_fs2 == true) {
        file = _store->openRead(_store->getSecondaryFS(), path);
      }
      if(file){

        // get file content
        int file_size = file.available();
        uint8_t buffer[file_size];
        file.read(buffer, file_size);

        // print hex
        mesh::Utils::printHex(Serial, buffer, file_size);
        Serial.print("\n");

        file.close();

      }

    } else if (memcmp(cli_command, "rm ", 3) == 0) {
      // get path from command e.g: "rm /adv_blobs"
      const char *path = &cli_command[3];
      MESH_DEBUG_PRINTLN("Removing file: %s", path);
      // ensure path is not empty, or root dir
      if(!path || strlen(path) == 0 || strcmp(path, "/") == 0){
        Serial.println("Invalid path provided");
      } else {
      bool is_fs2 = false;
      if (memcmp(path, "UserData/", 9) == 0) {
        path += 8; // skip "UserData"
      } else if (memcmp(path, "ExtraFS/", 8) == 0) {
        path += 7; // skip "ExtraFS"
        is_fs2 = true;
      }

        // remove file
        bool removed;
        if (is_fs2) {
          MESH_DEBUG_PRINTLN("Removing file from ExtraFS: %s", path);
          removed = _store->removeFile(_store->getSecondaryFS(), path);
        } else {
          MESH_DEBUG_PRINTLN("Removing file from UserData: %s", path);
          removed = _store->removeFile(path);
        }
        if(removed){
          Serial.println("File removed");
        } else {
          Serial.println("Failed to remove file");
        }

      }

    } else if (strcmp(cli_command, "reboot") == 0) {
      board.reboot();  // doesn't return
    } else {
      Serial.println("  Error: unknown command");
    }

    cli_command[0] = 0;  // reset command buffer
  }
}

void MyMesh::checkSerialInterface() {
  size_t len = _serial->checkRecvFrame(cmd_frame);
  if (len > 0) {
    handleCmdFrame(len);
  } else if (_iter_started              // check if our ContactsIterator is 'running'
             && !_serial->isWriteBusy() // don't spam the Serial Interface too quickly!
  ) {
    ContactInfo contact;
    if (_iter.hasNext(this, contact)) {
      if (contact.lastmod > _iter_filter_since) { // apply the 'since' filter
        writeContactRespFrame(RESP_CODE_CONTACT, contact);
        if (contact.lastmod > _most_recent_lastmod) {
          _most_recent_lastmod = contact.lastmod; // save for the RESP_CODE_END_OF_CONTACTS frame
        }
      }
    } else { // EOF
      out_frame[0] = RESP_CODE_END_OF_CONTACTS;
      memcpy(&out_frame[1], &_most_recent_lastmod,
             4); // include the most recent lastmod, so app can update their 'since'
      _serial->writeFrame(out_frame, 5);
      _iter_started = false;
    }
  //} else if (!_serial->isWriteBusy()) {
  //  checkConnections();    // TODO - deprecate the 'Connections' stuff
  }
}

void MyMesh::loop() {
  BaseChatMesh::loop();
  checkResends();
  if (_waiting_save.saveNow(millis(), _prefs.lou_waiting_save)) saveWaitingMessages();   // lou
  // lou: a message handed to a link that is gone is handed out again.
  if (_handover.handed() && !_serial->isConnected()) _handover.linkLost();

  if (_cli_rescue) {
    checkCLIRescueCmd();
  } else {
    checkSerialInterface();
#if defined(ENABLE_WIFI_INTERFACE) && defined(RP2040_PLATFORM) && !defined(ENABLE_USB_INTERFACE)
    // RP2040 WiFi builds are headless and have no way into the rescue CLI (that needs a
    // display + long-press), so serve config commands on the otherwise unused USB serial
    checkCLIRescueCmd();
#endif
  }

  // is there are pending dirty contacts write needed?
  if (dirty_contacts_expiry && millisHasNowPassed(dirty_contacts_expiry)) {
    saveContacts();
    dirty_contacts_expiry = 0;
  }

  autoScopeLoop();
  if (_sos_fix.waiting()) sosFixLoop();   // lou: L22-C10c
}

// lou: the second alarm, once a fix has come (helpers/SosMessage.h, L22-C10c).
void MyMesh::sosFixLoop() {
  LocationProvider* gps = sensors.getLocationProvider();
  bool fix = gps != NULL && gps->isValid() && sosPositionOk(sensors.node_lat, sensors.node_lon);
  SosFixStep step = _sos_fix.check(millis(), fix);
  if (step == SOS_FIX_SEND) {
    char text[SOS_TEXT_MAX];
    sosText(true, sensors.node_lat, sensors.node_lon, sosBattery(), text, sizeof(text));
    sendOnSosChannel(text);
  }
  if (step != SOS_FIX_NOTHING) sosFixEnd();
}

int MyMesh::sosBattery() {
#ifndef BATT_MIN_MILLIVOLTS
  #define BATT_MIN_MILLIVOLTS 3000
#endif
#ifndef BATT_MAX_MILLIVOLTS
  #define BATT_MAX_MILLIVOLTS 4200
#endif
  return sosBatteryPercent(board.getBattMilliVolts(), BATT_MIN_MILLIVOLTS, BATT_MAX_MILLIVOLTS);
}

// The wait is over: a GPS the alarm switched on goes off again.
void MyMesh::sosFixEnd() {
  _sos_fix.stop();
  if (_sos_fix.gpsWasOff() && !_prefs.gps_enabled) sensors.setSettingValue("gps", "0");
}

// To check if there is pending work
bool MyMesh::hasPendingWork() const {
#if defined(RX_POWERSAVING) && defined(WRAPPER_CLASS)
  if (radio_driver.isRxPowerSavingCalibrationActive()) return true;   // loop() samples the noise floor
#endif
  return _mgr->getOutboundTotal() > 0 || dirty_contacts_expiry != 0;
}

// How far a key read from a file can be trusted: 0 not at all (unread, or erased flash), 1 its
// bytes may be a key, 2 its public half is the one that belongs to its private half.
static int keyTrust(bool was_read, mesh::LocalIdentity& id) {
  uint8_t both[PRV_KEY_SIZE + PUB_KEY_SIZE];
  if (!was_read || id.writeTo(both, sizeof(both)) != sizeof(both)) return 0;
  if (!keyBytesPlausible(both, PRV_KEY_SIZE) || !keyBytesPlausible(&both[PRV_KEY_SIZE], PUB_KEY_SIZE)) return 0;
  mesh::LocalIdentity derived;
  derived.readFrom(both, PRV_KEY_SIZE);   // works the public half out of the private one
  return memcmp(derived.pub_key, &both[PRV_KEY_SIZE], PUB_KEY_SIZE) == 0 ? 2 : 1;
}

// True when self_id holds the radio's key. False when neither copy has one, and a new key is to
// be made, as on a radio that starts for the first time.
bool MyMesh::loadIdentityFromTwoCopies() {
  mesh::LocalIdentity second;
  int first_trust = keyTrust(_store->loadMainIdentity(self_id), self_id);
  int second_trust = keyTrust(_store->loadBackupIdentity(second), second);
  // A first copy that reads as a key is the key, unless its halves do not belong together and
  // the second copy's do: then the first is the damaged one. A key is never thrown away for a
  // doubt alone.
  bool first_sound = first_trust >= 1 && !(first_trust == 1 && second_trust == 2);
  bool second_sound = second_trust >= 1;
  bool alike = first_trust && second_trust && memcmp(self_id.pub_key, second.pub_key, PUB_KEY_SIZE) == 0;
  switch (twoCopies(first_sound, second_sound, alike)) {
    case TWO_COPIES_REFRESH_SECOND: _store->saveBackupIdentity(self_id); return true;
    case TWO_COPIES_RESTORE_FIRST: self_id = second; _store->saveMainIdentity(self_id); return true;
    case TWO_COPIES_NOTHING: return false;
    default: return true;
  }
}

// After the settings were read: a second copy is made of a file that read well, and a file that
// did not is replaced from a second copy that does.
void MyMesh::keepPrefsInTwoCopies() {
  bool first_sound = _store->prefsLoadedOk();
  if (first_sound) {
    // Another firmware (stock MeshCore) saved the file and dropped lou's own settings; the
    // second copy, written by lou before, still has them. Found on the bench 2026-12-05.
    if (!_store->prefsHaveLouKeys(false) && _store->prefsHaveLouKeys(true)) {
      NodePrefs* copy = new NodePrefs();
      if (_store->loadBackupPrefs(*copy)) {
        _prefs.takeLouSettingsFrom(*copy);
        savePrefs();
      }
      delete copy;
    }
    if (!_store->prefsCopiesAlike()) _store->copyPrefs(true);
  } else if (_store->loadBackupPrefs(_prefs)) {
    _store->copyPrefs(false);
  }
}

// One group message on the hashtag channel #sos. Its key comes from its name, as every hashtag
// channel's does, so nothing has to be set up on the radio to send; to hear others' alarms the
// app adds the channel like any other.
bool MyMesh::sendOnSosChannel(const char* text) {
  mesh::GroupChannel channel;
  memset(&channel, 0, sizeof(channel));
  mesh::Utils::sha256(channel.secret, 16, (const uint8_t*)SOS_CHANNEL_NAME, strlen(SOS_CHANNEL_NAME));
  mesh::Utils::sha256(channel.hash, sizeof(channel.hash), channel.secret, 16);
  return sendGroupMessage(getRTCClock()->getCurrentTimeUnique(), channel, _prefs.node_name, text, strlen(text));
}

void MyMesh::loadBlocked() {
  uint8_t bytes[BLOCK_FILE_LEN];
  File file = _store->openRead(BLOCK_FILE_NAME);
  int n = file ? file.read(bytes, sizeof(bytes)) : 0;
  if (file) file.close();
  if (n <= 0) {
    saveBlocked();   // none yet: an empty list, so the next start finds the file at once
    return;
  }
  _blocked.fromBytes(bytes, n);
}

// lou: written also when empty, for the same reason as the waiting messages' file (L22-X34).
void MyMesh::saveBlocked() {
  uint8_t bytes[BLOCK_FILE_LEN];
  _blocked.toBytes(bytes);
  File file = _store->openForWrite(BLOCK_FILE_NAME);
  if (!file) return;
  file.write(bytes, sizeof(bytes));
  file.close();
}

void MyMesh::tellResend(uint8_t kind, uint32_t first_code, uint8_t attempt, uint32_t wait) {
  if (!_serial->isConnected()) return;   // an app that comes back later asks nothing about old sends
  uint8_t frame[11];
  frame[0] = PUSH_CODE_LOU_RESEND;
  frame[1] = kind;
  memcpy(&frame[2], &first_code, 4);
  frame[6] = attempt;
  memcpy(&frame[7], &wait, 4);
  _serial->writeFrame(frame, sizeof(frame));
}

// One message whose wait is over, per turn of the loop: sent again, or given up.
void MyMesh::checkResends() {
  int slot = _resends.due(millis());
  if (slot < 0) return;
  const ResendEntry* entry = _resends.at(slot);
  ContactInfo* recipient = lookupContactByPubKey(entry->key, RESEND_KEY_LEN);
  if (recipient == NULL || !_resends.mayTryAgain(slot)) {   // the contact was removed, or every attempt is used
    tellResend(RESEND_TOLD_GAVE_UP, _resends.drop(slot), 0, 0);
    return;
  }
  uint8_t attempt = _resends.nextAttempt(slot);
  if (_resends.nextIsLast(slot)) resetPathTo(*recipient);   // as the stock app does before its last try
  uint32_t code = 0, wait = 0;
  if (sendMessage(*recipient, entry->timestamp, attempt, entry->text, code, wait) == MSG_SEND_FAILED) {
    tellResend(RESEND_TOLD_GAVE_UP, _resends.drop(slot), attempt, 0);
    return;
  }
  uint32_t first_code = entry->codes[0];
  _resends.sentAgain(slot, code, millis(), wait);
  tellResend(RESEND_TOLD_AGAIN, first_code, attempt, wait);
}

bool (*lou_notify_silenced)() = NULL;

bool MyMesh::notifySilencedNow() {
  QuietSettings s = { _prefs.lou_quiet_app != 0, _prefs.lou_quiet_from, _prefs.lou_quiet_to };
  return notifySilenced(s, _serial->isConnected(), quietLocalMinute(getRTCClock()->getCurrentTime(), _prefs.tz_offset));
}

void (*lou_before_power_off)() = NULL;

// One write per power-off: the newest waiting messages, as many as the file may hold.
// lou: the file is kept, with a count of 0 when nothing waits. On SPIFFS a file that is not there
// costs a scan of the whole file system at every look (0.57 s on a Heltec V4, backlog L22-X34).
void MyMesh::saveWaitingMessages() {
  static uint8_t lens[OFFLINE_QUEUE_SIZE];
  for (int i = 0; i < offline_queue_len; i++) lens[i] = offline_queue[i].len;
  int first = offline_queue_len > 0 ? waitingFirstToSave(lens, offline_queue_len) : 0;
  if (first > offline_queue_len) first = offline_queue_len;
  File file = _store->openForWrite(WAITING_FILE_NAME);
  if (!file) return;
  uint8_t header[WAITING_HEADER_LEN];
  waitingHeader(header, (uint16_t)(offline_queue_len - first));
  bool ok = file.write(header, WAITING_HEADER_LEN) == WAITING_HEADER_LEN;
  for (int i = first; ok && i < offline_queue_len; i++) {
    ok = file.write(&offline_queue[i].len, 1) == 1 &&
         file.write(offline_queue[i].buf, offline_queue[i].len) == offline_queue[i].len;
  }
  file.close();
  if (!ok) _store->removeFile(WAITING_FILE_NAME);   // half a file is worse than none
}

// The file with a count of 0, whatever the queue holds.
void MyMesh::emptyWaitingFile() {
  const int held = offline_queue_len;
  offline_queue_len = 0;
  saveWaitingMessages();
  offline_queue_len = held;
}

// A message left the queue from [position]: when it was the last one restored at start, the file is
// emptied now (lazy save off; with it on, its own save covers it).
void MyMesh::waitingLeftQueue(int position) {
  if (_restored.leftQueue(position) && _prefs.lou_waiting_save == 0) emptyWaitingFile();
}

// At start: what the last power-off saved, once. A file that is damaged gives what it holds up to
// the damage.
void MyMesh::loadWaitingMessages() {
  File file = _store->openRead(WAITING_FILE_NAME);
  if (file) {
    uint8_t header[WAITING_HEADER_LEN];
    int count = file.read(header, WAITING_HEADER_LEN) == WAITING_HEADER_LEN ? waitingHeaderCount(header) : -1;
    for (int i = 0; i < count && offline_queue_len < OFFLINE_QUEUE_SIZE; i++) {
      uint8_t len;
      if (file.read(&len, 1) != 1 || !waitingLengthOk(len, MAX_FRAME_SIZE)) break;
      Frame& slot = offline_queue[offline_queue_len];
      if (file.read(slot.buf, len) != len) break;
      slot.len = len;
      offline_queue_len++;
    }
    file.close();
    // With the lazy save on, the file stays as it is: it is the copy a crash falls back to until
    // the next save (a message the app took in between may then come again, which the app drops).
    // Without it, what was read stays in the file until the app has taken it (L22-X30), then the
    // file is emptied once; the file itself stays.
    if (waitingEmptyAfterLoad(count, offline_queue_len, _prefs.lou_waiting_save)) emptyWaitingFile();
    else if (_prefs.lou_waiting_save == 0) _restored.loaded(offline_queue_len);
  } else {
    saveWaitingMessages();   // no file yet: an empty one, so the next start finds it at once
  }
  lou_before_power_off = []() { the_mesh.saveWaitingMessages(); };
  lou_notify_silenced = []() { return the_mesh.notifySilencedNow(); };
}

void MyMesh::checkLowBattery() {
  uint32_t now = millis();
  if (!_low_battery.due(now)) return;
  if (_low_battery.reading(now, board.getBattMilliVolts(), _prefs.lou_lowbatt, board.isExternalPowered())) {
    savePrefs();
    saveWaitingMessages();
    board.powerOff();   // does not return on a board that can switch itself off
  }
}

void MyMesh::applyPowerLna(bool off_in_force) {
  // With the switch off and nothing owed, the board is not asked at all.
  if (_power_lna_none || (!off_in_force && !(_prefs.lou_power & POWER_LNA_RESTORE))) return;
  uint32_t now = millis();
  if (_power_lna_checked != 0 && now - _power_lna_checked < 2000) return;
  _power_lna_checked = now ? now : 1;
  char reply[64];
  reply[0] = 0;
  uint16_t before = _prefs.lou_power;
  if (!board.handleCommand("get radio.fem.rxgain", 0, reply) || reply[0] != '>') {
    _power_lna_none = true;                       // no amplifier, or none that can be switched
    _prefs.lou_power &= (uint16_t)~POWER_LNA_RESTORE;
  } else {
    switch (powerLnaStep(off_in_force, strcmp(reply, "> on") == 0, &_prefs.lou_power)) {
      case POWER_LNA_TURN_OFF: board.handleCommand("set radio.fem.rxgain off", 0, reply); break;
      case POWER_LNA_TURN_ON: board.handleCommand("set radio.fem.rxgain on", 0, reply); break;
      default: break;
    }
  }
  if (_prefs.lou_power != before) savePrefs();
}

void MyMesh::applyPowerRx(uint8_t rx_level) {
  if (rx_level == _power_rx_applied) return;
#if defined(RX_POWERSAVING) && defined(WRAPPER_CLASS)
  // A radio that was never asked and is asked for nothing is left as MeshCore drives it.
  if (!(rx_level == POWER_RX_OFF && _power_rx_applied == 0xFF && !_power_rx_ever)) {
    PowerRxPlan plan = powerRxPlan(rx_level);
    RxPowerSavingConfig config;
    config.enabled = plan.enabled ? 1 : 0;
    config.level = plan.level;
    config.preamble = plan.preamble;
    applyRxPowerSavingConfig(&config, _prefs.sf, _prefs.bw, &radio_driver);
    if (plan.enabled) _power_rx_ever = true;
  }
#endif
  _power_rx_applied = rx_level;
}
