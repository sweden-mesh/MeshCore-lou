// The forwarding filter (docs/filter.md, helpers/FilterLogic.h): rules set, read and switched
// live, by console or over the command plane; a new rule is a dry run. The rules are /filter.
#include "MyMesh.h"

#ifdef FORK_FILTER

#define FILTER_FILE        "/filter"
#define FILTER_REPLY_ROOM  150          // the list stops before the reply buffer does

// Same shape as AutoReply's and MqttControl's: the filesystem call differs per platform.
static File openRead(FILESYSTEM* fs, const char* filename) {
  #if defined(RP2040_PLATFORM)
    return fs->open(filename, "r");
  #else
    return fs->open(filename);
  #endif
}

static File openWrite(FILESYSTEM* fs, const char* filename) {
  #if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
    fs->remove(filename);
    return fs->open(filename, FILE_O_WRITE);
  #elif defined(RP2040_PLATFORM)
    return fs->open(filename, "w");
  #else
    return fs->open(filename, "w", true);
  #endif
}

void Fork::filterBegin() {
  if (!_mesh._fs->exists(FILTER_FILE)) return;
  File file = openRead(_mesh._fs, FILTER_FILE);
  if (!file) return;
  uint8_t buf[FILTER_CONFIG_BYTES];
  size_t len = file.read(buf, sizeof(buf));
  file.close();
  filterDecode(buf, len, _filter);
}

void Fork::filterSave() {
  uint8_t buf[FILTER_CONFIG_BYTES];
  size_t len = filterEncode(_filter, buf, sizeof(buf));
  File file = openWrite(_mesh._fs, FILTER_FILE);
  if (file) {
    file.write(buf, len);
    file.close();
  }
}

// Whether a rule that is on drops the packet; every rule that matches counts it.
bool Fork::filterDropsForward(const mesh::Packet* packet) {
  FilterFacts f = {};
  f.type = packet->getPayloadType();
  f.flood = packet->isRouteFlood();
  f.hops = packet->getPathHashCount();
  f.scoped = packet->hasTransportCodes();
  const RegionEntry* home = _mesh.region_map.getHomeRegion();
  for (const RegionEntry* r = _mesh.recv_pkt_region; home != NULL && r != NULL && !r->isWildcard();
       r = _mesh.region_map.findById(r->parent)) {
    if (r->id == home->id) { f.in_home = true; break; }
  }
  if (f.type == PAYLOAD_TYPE_ADVERT && packet->payload_len >= FILTER_FROM_MAX) {
    f.origin = packet->payload;
    f.origin_len = FILTER_FROM_MAX;
  } else if (f.hops > 0) {
    f.origin = packet->path;
    f.origin_len = packet->getPathHashSize();
  }
#ifdef FORK_RETX
  f.load_permille = upkeepLoadPermille(&_load, _mesh._ms->getMillis(), (uint32_t)_upkeep.retx_window * 1000UL);
#endif
  return filterDrops(_filter, FILTER_RULES, &f);
}

// `filter`, `filter <n>`, `filter add <conditions>`, `filter on|dry|del <n>`, `filter clear`.
bool Fork::handleFilterCommand(char* command, char* reply) {
  if (memcmp(command, "filter", 6) != 0 || (command[6] != 0 && command[6] != ' ')) return false;
  const char* arg = command[6] ? &command[7] : "";
  char text[FILTER_TEXT_MAX];
  if (*arg == 0) {
    int n = sprintf(reply, "> ");
    int count = 0;
    for (int i = 0; i < FILTER_RULES; i++) {
      if (!_filter[i].used) continue;
      n += snprintf(&reply[n], FILTER_REPLY_ROOM - n, "%s%d %s %u", count ? ", " : "", i + 1,
                    _filter[i].active ? "on" : "dry", (unsigned)_filter[i].matched);
      if (n >= FILTER_REPLY_ROOM) break;
      count++;
    }
    if (count == 0) strcpy(reply, "> no rules");
    return true;
  }
  if (memcmp(arg, "add ", 4) == 0) {
    const int at = filterFree(_filter);
    FilterRule r;
    if (!filterParse(&arg[4], &r)) {
      strcpy(reply, "Err - use: filter add type=<name> route=flood|direct hops>N unscoped from=<hex> reserve=<per mille>");
    } else if (at < 0) {
      sprintf(reply, "Err - all %d rules are in use: filter del <n> first", FILTER_RULES);
    } else {
      _filter[at] = r;
      filterSave();
      filterFormat(&r, text, sizeof(text));
      sprintf(reply, "OK - rule %d, dry run: %s", at + 1, text);
    }
    return true;
  }
  if (strcmp(arg, "clear") == 0) {
    memset(_filter, 0, sizeof(_filter));
    filterSave();
    strcpy(reply, "OK");
    return true;
  }
  const char* num = arg;
  int op = 0;                                  // 0 show, 1 on, 2 dry, 3 del
  if (memcmp(arg, "on ", 3) == 0) { op = 1; num = &arg[3]; }
  else if (memcmp(arg, "dry ", 4) == 0) { op = 2; num = &arg[4]; }
  else if (memcmp(arg, "del ", 4) == 0) { op = 3; num = &arg[4]; }
  uint32_t v;
  if (!filterNumber(num, num + strlen(num), 1, FILTER_RULES, &v) || !_filter[v - 1].used) {
    strcpy(reply, "Err - use: filter, filter <n>, filter add <conditions>, filter on|dry|del <n>, filter clear");
    return true;
  }
  FilterRule* r = &_filter[v - 1];
  if (op == 0) {
    filterFormat(r, text, sizeof(text));
    sprintf(reply, "> %u %s %s, %u matched", (unsigned)v, r->active ? "on" : "dry", text, (unsigned)r->matched);
    return true;
  }
  if (op == 3) memset(r, 0, sizeof(*r));
  else r->active = op == 1;
  filterSave();
  strcpy(reply, "OK");
  return true;
}

#endif
